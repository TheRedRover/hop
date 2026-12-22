#include "provisioning/controller.hpp"
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace hop::daemon::provisioning;
using hop::daemon::wifi::WifiConnector;
using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;

// Messages the controller receives and sends.
using hop::provisioning::Accepted;
using hop::provisioning::AttemptId;
using hop::provisioning::Configure;
using hop::provisioning::Error;
using hop::provisioning::Progress;
using hop::provisioning::Reply;
using hop::provisioning::Result;

// Codes inside those messages.
using hop::provisioning::ErrorCode;
using hop::provisioning::ProgressStage;
using hop::provisioning::ResultCode;

/** What the fakes did, in order, so tests can check replies against Wi-Fi and shutdown. */
using Log = std::vector<std::string>;

/** Records each Wi-Fi request and keeps its callbacks for the test to run. */
class FakeWifi final : public WifiConnector {
  public:
    /** Write to the shared log. */
    explicit FakeWifi(Log& log) : m_log(log) {}

    /** Keep the callbacks, or fail once if the test asked for it. */
    bool connect_async(const WifiCredentials& credentials, Callbacks callbacks) override {
        if (fail_next_start) {
            fail_next_start = false;
            m_log.emplace_back("start wifi failed");
            return false;
        }

        m_log.emplace_back("start wifi");
        received.push_back(credentials);
        requests.push_back(std::move(callbacks));
        return true;
    }

    std::vector<WifiCredentials> received; ///< Credentials of each request.
    std::vector<Callbacks> requests;       ///< Callbacks of each request.
    bool fail_next_start = false;          ///< Fail the next request.

  private:
    Log& m_log;
};

/** Records how setup ended. */
class FakeService final : public Service {
  public:
    /** Write to the shared log. */
    explicit FakeService(Log& log) : m_log(log) {}

    /** Record a successful end. */
    void complete_setup() override {
        m_log.emplace_back("complete setup");
    }

    /** Record a failed end. */
    void finish_with_failure() override {
        m_log.emplace_back("finish with failure");
    }

  private:
    Log& m_log;
};

/** Records the replies a configurator would receive. */
class FakeSession final : public Session {
  public:
    /** Write to the shared log. */
    explicit FakeSession(Log& log) : m_log(log) {}

    /** Record the reply and its place among the other actions. */
    void send(const Reply& reply) override {
        m_log.emplace_back("reply");
        replies.push_back(reply);
    }

    std::vector<Reply> replies; ///< Replies, in order.

  private:
    Log& m_log;
};

/** A Configure for a WPA2 network. */
Configure configure(AttemptId id, std::string_view passphrase = "testpass") {
    return {id, WifiCredentials{"HOP", passphrase, PersonalSecurity::Wpa2Wpa3}};
}

/** A controller wired to fakes, with one connected session. */
class ControllerTest : public testing::Test {
  protected:
    /** Create the controller, as hopd does when it starts. */
    void SetUp() override {
        restart();
    }

    /** Replace the controller, as a restart of hopd would. */
    void restart() {
        auto wifi_owner = std::make_unique<FakeWifi>(log);
        wifi            = wifi_owner.get();
        controller      = std::make_unique<Controller>(std::move(wifi_owner), service);
    }

    Log log;
    FakeService service{log};
    FakeWifi* wifi = nullptr;
    std::unique_ptr<Controller> controller;
    std::shared_ptr<FakeSession> session = std::make_shared<FakeSession>(log);
};

// Configure

/** The configurator learns that the attempt runs before Wi-Fi starts. */
TEST_F(ControllerTest, AcceptsBeforeStartingWifi) {
    controller->handle_configure(configure(42), session);

    EXPECT_EQ(log, (Log{"reply", "start wifi"}));
    EXPECT_EQ(session->replies, std::vector<Reply>{Accepted{42}});
    ASSERT_EQ(wifi->received.size(), 1U);
    EXPECT_EQ(wifi->received.at(0), configure(42).credentials);
}

/** Invalid credentials get an error and never reach Wi-Fi. */
TEST_F(ControllerTest, RejectsInvalidCredentialsWithoutStartingWifi) {
    controller->handle_configure(configure(42, "short"), session);

    const Error expected{42, ErrorCode::InvalidCredentials};
    EXPECT_EQ(log, Log{"reply"});
    EXPECT_EQ(session->replies, std::vector<Reply>{expected});
}

/** If the Wi-Fi request cannot be sent, hopd stops with a failure. */
TEST_F(ControllerTest, FinishesWhenWifiCannotStart) {
    wifi->fail_next_start = true;
    controller->handle_configure(configure(42), session);

    EXPECT_EQ(log, (Log{"reply", "start wifi failed", "finish with failure"}));
}

/** An unknown Wi-Fi outcome stops hopd with a failure, and later requests are dropped. */
TEST_F(ControllerTest, FinishesWhenWifiOutcomeIsUnknown) {
    controller->handle_configure(configure(42), session);
    log.clear();

    wifi->requests.at(0).unresolved();
    controller->handle_acknowledge({42}, session);
    EXPECT_EQ(log, Log{"finish with failure"});
}

/** Attempts live only in memory, so a restart forgets an unacknowledged success. */
TEST_F(ControllerTest, ForgetsUnacknowledgedSuccessOnRestart) {
    controller->handle_configure(configure(42), session);
    wifi->requests.at(0).complete(std::nullopt);
    restart();

    controller->handle_get_result({42}, session);
    EXPECT_EQ(session->replies.back(), Reply(Error{42, ErrorCode::UnknownAttempt}));

    controller->handle_configure(configure(43), session);
    EXPECT_EQ(session->replies.back(), Reply(Accepted{43}));
}

/** A request from a connection that has closed does nothing. */
TEST_F(ControllerTest, IgnoresRequestFromClosedConnection) {
    const std::weak_ptr<Session> closed = std::make_shared<FakeSession>(log);
    controller->handle_configure(configure(42), closed);

    EXPECT_TRUE(log.empty());
}

// Wi-Fi outcome

/** Success is reported, but setup stays open until the acknowledgement. */
TEST_F(ControllerTest, ReportsSuccessWithoutClosingSetup) {
    controller->handle_configure(configure(42), session);
    log.clear();

    wifi->requests.at(0).complete(std::nullopt);
    EXPECT_EQ(log, Log{"reply"});
    EXPECT_EQ(session->replies.back(), Reply(Result{42, std::nullopt}));
}

/** After a reconnect, GetResult makes the new session the one that gets the result. */
TEST_F(ControllerTest, DeliversResultToReconnectedSession) {
    controller->handle_configure(configure(42), session);
    session.reset();

    const auto reconnected = std::make_shared<FakeSession>(log);
    controller->handle_get_result({42}, reconnected);
    wifi->requests.at(0).complete(ResultCode::AuthenticationFailed);

    const std::vector<Reply> expected{Progress{42, ProgressStage::Connecting},
                                      Result{42, ResultCode::AuthenticationFailed}};
    EXPECT_EQ(reconnected->replies, expected);
}

/** Rejected requests from another session cannot take over the result. */
TEST_F(ControllerTest, RejectedRequestsCannotRedirectTheResult) {
    controller->handle_configure(configure(42), session);

    const auto other = std::make_shared<FakeSession>(log);
    controller->handle_get_result({99}, other);
    controller->handle_configure(configure(99), other);
    controller->handle_acknowledge({99}, other);
    wifi->requests.at(0).complete(std::nullopt);

    const std::vector<Reply> expected{Error{99, ErrorCode::UnknownAttempt},
                                      Error{99, ErrorCode::AttemptActive}};
    EXPECT_EQ(other->replies, expected);
    EXPECT_EQ(session->replies.back(), Reply(Result{42, std::nullopt}));
}

/** The result waits in the state if nobody is connected when Wi-Fi finishes. */
TEST_F(ControllerTest, KeepsResultWithoutConnectedSession) {
    controller->handle_configure(configure(42), session);
    session.reset();
    wifi->requests.at(0).complete(ResultCode::NetworkNotFound);

    const auto other = std::make_shared<FakeSession>(log);
    controller->handle_get_result({42}, other);

    const std::vector<Reply> expected{Result{42, ResultCode::NetworkNotFound}};
    EXPECT_EQ(other->replies, expected);
}

/** A late outcome of an earlier attempt does not finish the current one. */
TEST_F(ControllerTest, IgnoresOutcomeOfEarlierAttempt) {
    controller->handle_configure(configure(41), session);
    wifi->requests.at(0).complete(ResultCode::AuthenticationFailed);
    controller->handle_configure(configure(42), session);
    log.clear();

    wifi->requests.at(0).complete(std::nullopt);
    EXPECT_TRUE(log.empty());

    controller->handle_get_result({42}, session);
    EXPECT_EQ(session->replies.back(), Reply(Progress{42, ProgressStage::Connecting}));
}

// Acknowledge

/** Only an acknowledgement of the successful attempt ends setup, and only once. */
TEST_F(ControllerTest, CompletesSetupOnMatchingAcknowledge) {
    controller->handle_configure(configure(42), session);
    controller->handle_acknowledge({42}, session);
    wifi->requests.at(0).complete(std::nullopt);
    controller->handle_acknowledge({41}, session);
    EXPECT_EQ(log, (Log{"reply", "start wifi", "reply"}));

    log.clear();
    controller->handle_acknowledge({42}, session);
    controller->handle_acknowledge({42}, session);
    controller->handle_get_result({42}, session);
    EXPECT_EQ(log, Log{"complete setup"});
}

/** A failure cannot be acknowledged. */
TEST_F(ControllerTest, KeepsSetupOpenAfterAcknowledgingFailure) {
    controller->handle_configure(configure(42), session);
    wifi->requests.at(0).complete(ResultCode::Timeout);
    log.clear();

    controller->handle_acknowledge({42}, session);
    EXPECT_TRUE(log.empty());
}

} // namespace
