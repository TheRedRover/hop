#include "provisioning/controller.hpp"
#include "hop/provisioning/error_code.hpp"
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace hop::daemon::provisioning;
using hop::daemon::storage::Store;
using hop::daemon::wifi::Activation;
using hop::daemon::wifi::ActivationId;
using hop::daemon::wifi::ConnectionUuid;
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

constexpr ConnectionUuid PROFILE_A{0xAA};
constexpr ConnectionUuid PROFILE_B{0xBB};

/** Shared log so tests can check the order of saves, replies and Wi-Fi calls. */
using Log = std::vector<std::string>;

/** In-memory store that can fail selected writes. */
class FakeStore final : public Store {
  public:
    explicit FakeStore(Log& log, std::optional<State> initial = IdleState{})
        : saved(std::move(initial)), m_log(log) {}

    std::optional<State> load() const noexcept override {
        return saved;
    }

    bool save(const State& state) noexcept override {
        if (fail_next_save) {
            fail_next_save = false;
            m_log.push_back("save failed");
            return false;
        }

        m_log.push_back("save");
        saved = state;
        return true;
    }

    std::optional<State> saved;
    bool fail_next_save = false;

  private:
    Log& m_log;
};

/** Records each Wi-Fi connection and keeps its completion for the test to invoke. Can fail
 * to send a selected start or lookup request. */
class FakeWifi final : public Activation {
  public:
    explicit FakeWifi(Log& log) : m_log(log) {}

    bool start_async(ActivationId activation, WifiCredentials credentials,
                     Callbacks callbacks) override {
        if (fail_next_start) {
            fail_next_start = false;
            m_log.push_back("start wifi failed");
            return false;
        }

        m_log.push_back("start wifi");
        started.push_back(activation);
        received.push_back(std::move(credentials));
        requests.push_back(std::move(callbacks));
        return true;
    }

    bool find_outcome_async(ActivationId activation, Callbacks callbacks,
                            std::optional<ResultCode> cleanup) override {
        if (fail_next_find) {
            fail_next_find = false;
            m_log.push_back("find wifi outcome failed");
            return false;
        }

        m_log.push_back("find wifi outcome");
        outcome_queries.push_back(activation);
        requests.push_back(std::move(callbacks));
        pending_cleanup = cleanup;
        return true;
    }

    std::vector<ActivationId> started;
    std::vector<ActivationId> outcome_queries;
    std::vector<WifiCredentials> received;
    std::vector<Callbacks> requests;
    std::optional<ResultCode> pending_cleanup;
    bool fail_next_start = false;
    bool fail_next_find = false;

  private:
    Log& m_log;
};

class FakeService final : public Service {
  public:
    explicit FakeService(Log& log) : m_log(log) {}

    void finish_with_success() override {
        m_log.push_back("finish with success");
    }

    void finish_with_failure() override {
        m_log.push_back("finish with failure");
    }

  private:
    Log& m_log;
};

class FakeSession final : public Session {
  public:
    explicit FakeSession(Log& log) : m_log(log) {}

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

/** Wires a controller to fakes. Profile UUIDs come from a fixed list. */
class ControllerTest : public testing::Test {
  protected:
    void create(std::optional<State> initial = IdleState{}) {
        store = std::make_unique<FakeStore>(log, std::move(initial));
        auto wifi_owner = std::make_unique<FakeWifi>(log);
        wifi = wifi_owner.get();
        controller = std::make_unique<Controller>(std::move(wifi_owner), *store, service,
                                                  [this] { return uuids.at(next_uuid++); });
    }

    void SetUp() override {
        create();
    }

    Log log;
    FakeService service{log};
    std::vector<ConnectionUuid> uuids{PROFILE_A, PROFILE_B};
    std::size_t next_uuid = 0;
    std::unique_ptr<FakeStore> store;
    FakeWifi* wifi = nullptr;
    std::unique_ptr<Controller> controller;
    std::shared_ptr<FakeSession> session = std::make_shared<FakeSession>(log);
};

// -----------------------------------------------------------------------------
// Startup
// -----------------------------------------------------------------------------

TEST_F(ControllerTest, RunsSetupFromIdle) {
    EXPECT_EQ(controller->start(), StartupResult::RunSetup);
    EXPECT_TRUE(log.empty());
}

TEST_F(ControllerTest, ExitsWithoutBleWhenAlreadyCompleted) {
    create(CompletedState{42});
    EXPECT_EQ(controller->start(), StartupResult::AlreadyCompleted);
    controller->handle_get_result({42}, session);
    EXPECT_TRUE(log.empty());
}

TEST_F(ControllerTest, ReportsUnreadableStorage) {
    create(std::nullopt);
    EXPECT_EQ(controller->start(), StartupResult::StorageError);
    controller->handle_configure(configure(42), session);
    EXPECT_TRUE(log.empty());
}

TEST_F(ControllerTest, FindsOutcomeOfInterruptedWifi) {
    create(StartingState{{42, PROFILE_A}});
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
    EXPECT_EQ(wifi->outcome_queries, (std::vector<ActivationId>{{42, PROFILE_A}}));

    controller->handle_get_result({42}, session);
    wifi->requests.at(0).complete(ResultCode::Interrupted);
    EXPECT_EQ(store->saved, State{(FailedState{42, ResultCode::Interrupted})});
    EXPECT_EQ(session->replies, (std::vector<Reply>{Progress{42, ProgressStage::Connecting},
                                                    Result{42, ResultCode::Interrupted}}));
}

TEST_F(ControllerTest, IgnoresRequestsBeforeStart) {
    controller->handle_configure(configure(42), session);
    EXPECT_TRUE(log.empty());
}

// -----------------------------------------------------------------------------
// Configure
// -----------------------------------------------------------------------------

TEST_F(ControllerTest, SavesBeforeReplyingAndStartingWifi) {
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
    controller->handle_configure(configure(42), session);

    EXPECT_EQ(log, (Log{"save", "reply", "start wifi"}));
    EXPECT_EQ(store->saved, (State{StartingState{{42, PROFILE_A}}}));
    EXPECT_EQ(session->replies, std::vector<Reply>{Accepted{42}});
    EXPECT_EQ(wifi->started, (std::vector<ActivationId>{{42, PROFILE_A}}));
    EXPECT_EQ(wifi->received.at(0), configure(42).credentials);
}

TEST_F(ControllerTest, RefusesAttemptThatCannotBeSaved) {
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
    store->fail_next_save = true;
    controller->handle_configure(configure(42), session);

    EXPECT_EQ(log, (Log{"save failed", "reply"}));
    EXPECT_EQ(session->replies, std::vector<Reply>{(Error{42, ErrorCode::StorageWriteFailed})});
    EXPECT_TRUE(wifi->started.empty());

    // The state did not change, so the same request can be retried.
    controller->handle_configure(configure(42), session);
    EXPECT_EQ(wifi->started, (std::vector<ActivationId>{{42, PROFILE_B}}));
}

TEST_F(ControllerTest, RejectsInvalidCredentialsWithoutWriting) {
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
    controller->handle_configure(configure(42, "short"), session);

    EXPECT_EQ(log, Log{"reply"});
    EXPECT_EQ(session->replies, std::vector<Reply>{(Error{42, ErrorCode::InvalidCredentials})});
}

/** The request never reached NetworkManager: finish with a failure and keep Starting saved. */
TEST_F(ControllerTest, FinishesWhenWifiCannotStart) {
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
    wifi->fail_next_start = true;
    controller->handle_configure(configure(42), session);

    EXPECT_EQ(log, (Log{"save", "reply", "start wifi failed", "finish with failure"}));
    EXPECT_EQ(store->saved, State{(StartingState{{42, PROFILE_A}})});
}

/** A lookup that cannot be sent stops the daemon, so systemd retries the recovery. */
TEST_F(ControllerTest, FinishesWhenWifiOutcomeCannotBeFound) {
    create(StartingState{{42, PROFILE_A}});
    wifi->fail_next_find = true;
    // The service has already been told to stop, whatever start() returns.
    static_cast<void>(controller->start());

    EXPECT_EQ(log, (Log{"find wifi outcome failed", "finish with failure"}));
    EXPECT_EQ(store->saved, State{(StartingState{{42, PROFILE_A}})});
}

/** After the restart, recovery reports the attempt whose request was never sent. */
TEST_F(ControllerTest, FinishesWhenWifiLookupFails) {
    create(StartingState{{42, PROFILE_A}});
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);

    wifi->requests.at(0).unresolved();

    EXPECT_EQ(log, (Log{"find wifi outcome", "finish with failure"}));
    EXPECT_EQ(store->saved, State{(StartingState{{42, PROFILE_A}})});
}

TEST_F(ControllerTest, RecoversPendingCleanupBeforePublishingFailure) {
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
    controller->handle_configure(configure(42), session);
    log.clear();
    wifi->requests.at(0).cleanup_started(ResultCode::Timeout);
    EXPECT_EQ(log, (Log{"save"}));
    wifi->requests.at(0).unresolved();
    EXPECT_EQ(log, (Log{"save", "finish with failure"}));
    EXPECT_EQ(store->saved, State{(CleanupState{{42, PROFILE_A}, ResultCode::Timeout})});

    create(store->saved);
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
    EXPECT_EQ(wifi->pending_cleanup, ResultCode::Timeout);
    EXPECT_EQ(wifi->outcome_queries, (std::vector<ActivationId>{{42, PROFILE_A}}));
    controller->handle_get_result({42}, session);
    EXPECT_EQ(session->replies.back(), Reply{(Progress{42, ProgressStage::CleaningUp})});
    wifi->requests.at(0).complete(ResultCode::Timeout);
    EXPECT_EQ(session->replies.back(), Reply{(Result{42, ResultCode::Timeout})});
    EXPECT_EQ(store->saved, State{(FailedState{42, ResultCode::Timeout})});
}

TEST_F(ControllerTest, ReportsCleanupWhileTheFirstDeleteIsPending) {
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
    controller->handle_configure(configure(42), session);
    wifi->requests.at(0).cleanup_started(ResultCode::AuthenticationFailed);
    controller->handle_get_result({42}, session);
    EXPECT_EQ(session->replies.back(), Reply{(Progress{42, ProgressStage::CleaningUp})});

    wifi->requests.at(0).complete(ResultCode::AuthenticationFailed);
    EXPECT_EQ(session->replies.back(), Reply{(Result{42, ResultCode::AuthenticationFailed})});
}

TEST_F(ControllerTest, FailedCleanupSaveStopsWithoutPublishingTheOutcome) {
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
    controller->handle_configure(configure(42), session);
    log.clear();
    store->fail_next_save = true;
    wifi->requests.at(0).cleanup_started(ResultCode::Timeout);
    wifi->requests.at(0).complete(ResultCode::Timeout);
    EXPECT_EQ(log, (Log{"save failed", "finish with failure"}));
    EXPECT_EQ(store->saved, State{(StartingState{{42, PROFILE_A}})});
}

TEST_F(ControllerTest, ReportsUnsentAttemptAfterRestart) {
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
    wifi->fail_next_start = true;
    controller->handle_configure(configure(42), session);

    create(store->saved);
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
    EXPECT_EQ(wifi->outcome_queries, (std::vector<ActivationId>{{42, PROFILE_A}}));

    wifi->requests.at(0).complete(ResultCode::Interrupted);
    EXPECT_EQ(store->saved, State{(FailedState{42, ResultCode::Interrupted})});
}

TEST_F(ControllerTest, IgnoresRequestFromClosedConnection) {
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
    std::weak_ptr<Session> closed = std::make_shared<FakeSession>(log);
    controller->handle_configure(configure(42), closed);
    EXPECT_TRUE(log.empty());
}

// -----------------------------------------------------------------------------
// Wi-Fi outcome
// -----------------------------------------------------------------------------

TEST_F(ControllerTest, SavesResultBeforeReporting) {
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
    controller->handle_configure(configure(42), session);
    log.clear();

    wifi->requests.at(0).complete(std::nullopt);
    EXPECT_EQ(log, (Log{"save", "reply"}));
    EXPECT_EQ(store->saved, State{ConfiguredState{42}});
    EXPECT_EQ(session->replies.back(), Reply{(Result{42, std::nullopt})});
}

/** A result that finishes after a reconnect reaches the new session. */
TEST_F(ControllerTest, DeliversResultToCurrentSession) {
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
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
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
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
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
    controller->handle_configure(configure(42), session);
    session.reset();
    auto other = std::make_shared<FakeSession>(log);
    controller->handle_get_result({99}, other);
    wifi->requests.at(0).complete(std::nullopt);
    EXPECT_EQ(other->replies, (std::vector<Reply>{Error{99, ErrorCode::UnknownAttempt}}));
    EXPECT_EQ(store->saved, State{ConfiguredState{42}});
}

TEST_F(ControllerTest, SavesResultWithoutConnectedSession) {
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
    controller->handle_configure(configure(42), session);
    session.reset();

    wifi->requests.at(0).complete(ResultCode::NetworkNotFound);
    EXPECT_EQ(store->saved, State{(FailedState{42, ResultCode::NetworkNotFound})});
}

/** The Wi-Fi outcome cannot be saved: finish with a failure instead of replying. */
TEST_F(ControllerTest, FinishesWhenResultCannotBeSaved) {
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
    controller->handle_configure(configure(42), session);
    log.clear();

    store->fail_next_save = true;
    wifi->requests.at(0).complete(std::nullopt);
    EXPECT_EQ(log, (Log{"save failed", "finish with failure"}));

    controller->handle_get_result({42}, session);
    EXPECT_EQ(log.size(), 2u);
}

TEST_F(ControllerTest, IgnoresCompletionOfEarlierAttempt) {
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);
    controller->handle_configure(configure(41), session);
    wifi->requests.at(0).complete(ResultCode::AuthenticationFailed);
    controller->handle_configure(configure(42), session);
    log.clear();

    // A duplicate callback from the first Wi-Fi connection must not finish the second one.
    wifi->requests.at(0).complete(std::nullopt);
    EXPECT_TRUE(log.empty());
    EXPECT_EQ(store->saved, (State{StartingState{{42, PROFILE_B}}}));
}

// -----------------------------------------------------------------------------
// Acknowledge
// -----------------------------------------------------------------------------

TEST_F(ControllerTest, StopsOnlyAfterSavingAcknowledgement) {
    create(ConfiguredState{42});
    ASSERT_EQ(controller->start(), StartupResult::RunSetup);

    store->fail_next_save = true;
    controller->handle_acknowledge({42}, session);
    EXPECT_EQ(log, (Log{"save failed", "reply"}));
    EXPECT_EQ(session->replies, std::vector<Reply>{(Error{42, ErrorCode::StorageWriteFailed})});

    log.clear();
    controller->handle_acknowledge({42}, session);
    EXPECT_EQ(log, (Log{"save", "finish with success"}));
    EXPECT_EQ(store->saved, State{CompletedState{42}});

    // Setup is closed. Later requests are ignored until the process exits.
    controller->handle_get_result({42}, session);
    EXPECT_EQ(log.size(), 2u);
}

} // namespace
