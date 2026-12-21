#include "provisioning/controller.hpp"
#include "hop/provisioning/error_code.hpp"
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace hop::daemon::provisioning;
using hop::daemon::wifi::Activation;
using hop::provisioning::Accepted;
using hop::provisioning::Configure;
using hop::provisioning::Error;
using hop::provisioning::ErrorCode;
using hop::provisioning::Progress;
using hop::provisioning::ProgressStage;
using hop::provisioning::Reply;
using hop::provisioning::Result;
using hop::provisioning::ResultCode;
using hop::wifi::PersonalAuth;
using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;

/** Shared log so tests can check the order of replies, Wi-Fi calls and shutdown. */
using Log = std::vector<std::string>;

/** Record each request and keep its callbacks for the test. */
class FakeWifi final : public Activation {
  public:
    /** Share the action log so tests can check when activation starts. */
    explicit FakeWifi(Log& log) : m_log(log) {}

    /**
     * Return true after storing the asynchronous callbacks, or false on a simulated start failure.
     */
    bool start_async(const WifiCredentials& credentials, Callbacks callbacks) override {
        if (fail_next_start) {
            fail_next_start = false;
            m_log.push_back("start wifi failed");
            return false;
        }

        m_log.push_back("start wifi");
        received.push_back(credentials);
        requests.push_back(std::move(callbacks));
        return true;
    }

    std::vector<WifiCredentials> received;
    std::vector<Callbacks> requests;
    bool fail_next_start = false;

  private:
    Log& m_log;
};

class FakeService final : public Service {
  public:
    /** Record shutdown requests alongside the Wi-Fi and session events. */
    explicit FakeService(Log& log) : m_log(log) {}

    /** Record a successful shutdown without touching the completion flag. */
    void complete_setup() override {
        m_log.push_back("complete setup");
    }

    /** Record a failed shutdown without stopping the test process. */
    void finish_with_failure() override {
        m_log.push_back("finish with failure");
    }

  private:
    Log& m_log;
};

class FakeSession final : public Session {
  public:
    /** Share the action log so tests can check reply ordering. */
    explicit FakeSession(Log& log) : m_log(log) {}

    /** Record the reply and its place in the action sequence. */
    void send(Reply reply) override {
        m_log.push_back("reply");
        replies.push_back(std::move(reply));
    }

    std::vector<Reply> replies;

  private:
    Log& m_log;
};

Configure configure(hop::provisioning::AttemptId id, std::string passphrase = "testpass") {
    return {id, {"HOP", PersonalAuth{std::move(passphrase), PersonalSecurity::Wpa2Wpa3}}};
}

/** Wires a controller to fakes. */
class ControllerTest : public testing::Test {
  protected:
    void create() {
        auto wifi_owner = std::make_unique<FakeWifi>(log);
        wifi = wifi_owner.get();
        controller = std::make_unique<Controller>(std::move(wifi_owner), service);
    }

    void SetUp() override {
        create();
    }

    Log log;
    FakeService service{log};
    FakeWifi* wifi = nullptr;
    std::unique_ptr<Controller> controller;
    std::shared_ptr<FakeSession> session = std::make_shared<FakeSession>(log);
};

// -----------------------------------------------------------------------------
// Configure
// -----------------------------------------------------------------------------

TEST_F(ControllerTest, AcceptsBeforeStartingWifi) {
    controller->handle_configure(configure(42), session);

    EXPECT_EQ(log, (Log{"reply", "start wifi"}));
    EXPECT_EQ(session->replies, std::vector<Reply>{Accepted{42}});
    ASSERT_EQ(wifi->requests.size(), 1u);
    EXPECT_EQ(wifi->received.at(0), configure(42).credentials);
}

TEST_F(ControllerTest, RejectsInvalidCredentialsWithoutStartingWifi) {
    controller->handle_configure(configure(42, "short"), session);

    EXPECT_EQ(log, Log{"reply"});
    EXPECT_EQ(session->replies, std::vector<Reply>{(Error{42, ErrorCode::InvalidCredentials})});
}

TEST_F(ControllerTest, FinishesWhenWifiCannotStart) {
    wifi->fail_next_start = true;
    controller->handle_configure(configure(42), session);

    EXPECT_EQ(log, (Log{"reply", "start wifi failed", "finish with failure"}));
}

TEST_F(ControllerTest, StopsWithoutCompletingSetupWhenWifiOutcomeIsUnknown) {
    controller->handle_configure(configure(42), session);
    log.clear();
    wifi->requests.at(0).unresolved();
    controller->handle_acknowledge({42}, session);
    EXPECT_EQ(log, Log{"finish with failure"});
}

TEST_F(ControllerTest, ForgetsUnacknowledgedSuccessOnRestart) {
    controller->handle_configure(configure(42), session);
    wifi->requests.at(0).complete(std::nullopt);
    create();

    controller->handle_get_result({42}, session);
    EXPECT_EQ(session->replies.back(), Reply(Error{42, ErrorCode::UnknownAttempt}));
    controller->handle_configure(configure(43), session);
    EXPECT_EQ(session->replies.back(), Reply(Accepted{43}));
}

TEST_F(ControllerTest, IgnoresRequestFromClosedConnection) {
    std::weak_ptr<Session> closed = std::make_shared<FakeSession>(log);
    controller->handle_configure(configure(42), closed);
    EXPECT_TRUE(log.empty());
}

// -----------------------------------------------------------------------------
// Wi-Fi outcome
// -----------------------------------------------------------------------------

TEST_F(ControllerTest, ReportsSuccessWithoutClosingSetup) {
    controller->handle_configure(configure(42), session);
    log.clear();

    wifi->requests.at(0).complete(std::nullopt);
    EXPECT_EQ(log, (Log{"reply"}));
    EXPECT_EQ(session->replies.back(), Reply{(Result{42, std::nullopt})});
}

/** A matching GetResult subscribes the new session to the pending result. */
TEST_F(ControllerTest, DeliversResultToCurrentSession) {
    controller->handle_configure(configure(42), session);
    session.reset();

    auto reconnected = std::make_shared<FakeSession>(log);
    controller->handle_get_result({42}, reconnected);
    wifi->requests.at(0).complete(ResultCode::AuthenticationFailed);
    EXPECT_EQ(reconnected->replies,
              (std::vector<Reply>{Progress{42, ProgressStage::Connecting},
                                  Result{42, ResultCode::AuthenticationFailed}}));
}

TEST_F(ControllerTest, RejectedRequestsCannotRedirectTheOutcome) {
    controller->handle_configure(configure(42), session);
    auto other = std::make_shared<FakeSession>(log);
    controller->handle_get_result({99}, other);
    controller->handle_configure(configure(99), other);
    controller->handle_acknowledge({99}, other);
    wifi->requests.at(0).complete(std::nullopt);
    EXPECT_EQ(other->replies, (std::vector<Reply>{Error{99, ErrorCode::UnknownAttempt},
                                                  Error{99, ErrorCode::AttemptActive}}));
    EXPECT_EQ(session->replies.back(), Reply(Result{42, std::nullopt}));
}

TEST_F(ControllerTest, UnrelatedQueryAfterDisconnectGetsOnlyItsOwnError) {
    controller->handle_configure(configure(42), session);
    session.reset();
    auto other = std::make_shared<FakeSession>(log);
    controller->handle_get_result({99}, other);
    wifi->requests.at(0).complete(std::nullopt);
    EXPECT_EQ(other->replies, (std::vector<Reply>{Error{99, ErrorCode::UnknownAttempt}}));
}

TEST_F(ControllerTest, RetainsResultWithoutConnectedSession) {
    controller->handle_configure(configure(42), session);
    session.reset();

    wifi->requests.at(0).complete(ResultCode::NetworkNotFound);
    auto other = std::make_shared<FakeSession>(log);
    controller->handle_get_result({42}, other);
    EXPECT_EQ(other->replies, (std::vector<Reply>{Result{42, ResultCode::NetworkNotFound}}));
}

TEST_F(ControllerTest, IgnoresCompletionOfEarlierAttempt) {
    controller->handle_configure(configure(41), session);
    wifi->requests.at(0).complete(ResultCode::AuthenticationFailed);
    controller->handle_configure(configure(42), session);
    log.clear();

    // A duplicate callback from the first Wi-Fi connection must not finish the second one.
    wifi->requests.at(0).complete(std::nullopt);
    EXPECT_TRUE(log.empty());
    controller->handle_get_result({42}, session);
    EXPECT_EQ(session->replies.back(), Reply(Progress{42, ProgressStage::Connecting}));
}

TEST_F(ControllerTest, IgnoresOldCallbacksEvenWhenTheAttemptIdIsReused) {
    controller->handle_configure(configure(41), session);
    wifi->requests.at(0).complete(ResultCode::Timeout);
    controller->handle_configure(configure(42), session);
    wifi->requests.at(1).complete(ResultCode::NetworkNotFound);
    controller->handle_configure(configure(41), session);
    ASSERT_EQ(wifi->requests.size(), 3u);
    log.clear();

    wifi->requests.at(0).complete(std::nullopt);
    wifi->requests.at(0).unresolved();
    EXPECT_TRUE(log.empty());

    controller->handle_get_result({41}, session);
    EXPECT_EQ(session->replies.back(), Reply(Progress{41, ProgressStage::Connecting}));
    wifi->requests.at(2).complete(std::nullopt);
    EXPECT_EQ(session->replies.back(), Reply(Result{41, std::nullopt}));
}

// -----------------------------------------------------------------------------
// Acknowledge
// -----------------------------------------------------------------------------

TEST_F(ControllerTest, OnlyMatchingAcknowledgementAfterSuccessCompletesSetup) {
    controller->handle_configure(configure(42), session);
    controller->handle_acknowledge({42}, session);
    wifi->requests.at(0).complete(std::nullopt);
    controller->handle_acknowledge({41}, session);
    EXPECT_EQ(log, (Log{"reply", "start wifi", "reply"}));

    session.reset();
    auto other = std::make_shared<FakeSession>(log);
    controller->handle_get_result({42}, other);
    EXPECT_EQ(other->replies.back(), Reply(Result{42, std::nullopt}));

    log.clear();
    controller->handle_acknowledge({42}, other);
    controller->handle_acknowledge({42}, other);
    controller->handle_get_result({42}, other);
    EXPECT_EQ(log, Log{"complete setup"});
}

TEST_F(ControllerTest, AcknowledgingFailureDoesNotCloseSetup) {
    controller->handle_configure(configure(42), session);
    wifi->requests.at(0).complete(ResultCode::Timeout);
    log.clear();
    controller->handle_acknowledge({42}, session);
    EXPECT_TRUE(log.empty());
}

} // namespace
