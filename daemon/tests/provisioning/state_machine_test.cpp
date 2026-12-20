#include "provisioning/state_machine.hpp"
#include "hop/provisioning/error_code.hpp"
#include <gtest/gtest.h>

namespace {

using namespace hop::daemon::provisioning;
using hop::daemon::wifi::ActivationId;
using hop::daemon::wifi::ConnectionUuid;
using hop::provisioning::Accepted;
using hop::provisioning::AttemptId;
using hop::provisioning::Error;
using hop::provisioning::ErrorCode;
using hop::provisioning::Progress;
using hop::provisioning::ProgressStage;
using hop::provisioning::Result;
using hop::provisioning::ResultCode;

constexpr ConnectionUuid PROFILE_A{0xAA};
constexpr ConnectionUuid PROFILE_B{0xBB};
constexpr ActivationId ACTIVATION_42{42, PROFILE_A};

ConfigureRequest valid_request(AttemptId id, ConnectionUuid profile = PROFILE_A) {
    return {{id, profile}, true};
}

ConfigureRequest invalid_request(AttemptId id) {
    return {{id, PROFILE_A}, false};
}

/** The actions of a read-only request: a single message to the configurator. */
Actions replies(hop::provisioning::Reply message) {
    return {SendToConfigurator{std::move(message)}};
}

/** A transition that only replies and keeps the state. */
Transition reply_only(hop::provisioning::Reply message) {
    return {std::nullopt, {SendToConfigurator{std::move(message)}}, {}};
}

Transition rejected(AttemptId id, ErrorCode code) {
    return reply_only(Error{id, code});
}

/** Save Starting, then reply Accepted and start Wi-Fi. A failed save replies StorageWriteFailed. */
Transition accepted(const ActivationId& activation) {
    const auto id = activation.attempt_id;
    return {StartingState{activation},
            {SendToConfigurator{Accepted{id}}, StartWifi{activation}},
            {SendToConfigurator{Error{id, ErrorCode::StorageWriteFailed}}}};
}

const Transition IGNORED{};

// -----------------------------------------------------------------------------
// Idle
// -----------------------------------------------------------------------------

TEST(StateMachineIdle, AcceptsValidConfigure) {
    const StateMachine machine(IdleState{});
    EXPECT_EQ(machine.on_configure(valid_request(42)), accepted(ACTIVATION_42));
}

TEST(StateMachineIdle, RejectsInvalidCredentials) {
    const StateMachine machine(IdleState{});
    EXPECT_EQ(machine.on_configure(invalid_request(42)),
              rejected(42, ErrorCode::InvalidCredentials));
}

TEST(StateMachineIdle, KnowsNoAttempt) {
    const StateMachine machine(IdleState{});
    EXPECT_EQ(machine.on_get_result(42), replies(Error{42, ErrorCode::UnknownAttempt}));
}

TEST(StateMachineIdle, IgnoresAcknowledgeAndWifiOutcome) {
    const StateMachine machine(IdleState{});
    EXPECT_EQ(machine.on_acknowledge(42), IGNORED);
    EXPECT_EQ(machine.on_wifi_finished(ACTIVATION_42, std::nullopt), IGNORED);
    EXPECT_EQ(machine.on_startup(), Actions{});
}

// -----------------------------------------------------------------------------
// Failed
// -----------------------------------------------------------------------------

TEST(StateMachineFailed, AcceptsRetryWithFreshId) {
    const StateMachine machine(FailedState{41, ResultCode::AuthenticationFailed});
    EXPECT_EQ(machine.on_configure(valid_request(42)), accepted(ACTIVATION_42));
}

TEST(StateMachineFailed, RejectsReusedIdAndInvalidCredentials) {
    const StateMachine machine(FailedState{41, ResultCode::AuthenticationFailed});
    EXPECT_EQ(machine.on_configure(valid_request(41)),
              rejected(41, ErrorCode::AttemptAlreadyCompleted));
    EXPECT_EQ(machine.on_configure(invalid_request(42)),
              rejected(42, ErrorCode::InvalidCredentials));
}

TEST(StateMachineFailed, ReportsOnlyTheLatestFailure) {
    const StateMachine machine(FailedState{41, ResultCode::AuthenticationFailed});
    EXPECT_EQ(machine.on_get_result(41), replies(Result{41, ResultCode::AuthenticationFailed}));
    EXPECT_EQ(machine.on_get_result(40), replies(Error{40, ErrorCode::UnknownAttempt}));
}

TEST(StateMachineFailed, IgnoresAcknowledge) {
    const StateMachine machine(FailedState{41, ResultCode::AuthenticationFailed});
    EXPECT_EQ(machine.on_acknowledge(41), IGNORED);
}

// -----------------------------------------------------------------------------
// Starting
// -----------------------------------------------------------------------------

TEST(StateMachineStarting, FindsWifiOutcomeAfterRestart) {
    const StateMachine machine(StartingState{ACTIVATION_42});
    EXPECT_EQ(machine.on_startup(), (Actions{FindWifiOutcome{ACTIVATION_42}}));
}

TEST(StateMachineStarting, RejectsEveryConfigure) {
    const StateMachine machine(StartingState{ACTIVATION_42});
    EXPECT_EQ(machine.on_configure(valid_request(42)), rejected(42, ErrorCode::AttemptActive));
    EXPECT_EQ(machine.on_configure(valid_request(43)), rejected(43, ErrorCode::AttemptActive));
    EXPECT_EQ(machine.on_configure(invalid_request(43)), rejected(43, ErrorCode::AttemptActive));
}

TEST(StateMachineStarting, ReportsProgressForActiveAttempt) {
    const StateMachine machine(StartingState{ACTIVATION_42});
    EXPECT_EQ(machine.on_get_result(42), replies(Progress{42, ProgressStage::Connecting}));
    EXPECT_EQ(machine.on_get_result(41), replies(Error{41, ErrorCode::UnknownAttempt}));
}

TEST(StateMachineStarting, SavesSuccessBeforeReporting) {
    const StateMachine machine(StartingState{ACTIVATION_42});
    const Transition expected{
        ConfiguredState{42}, {SendToConfigurator{Result{42, std::nullopt}}}, {FinishWithFailure{}}};
    EXPECT_EQ(machine.on_wifi_finished(ACTIVATION_42, std::nullopt), expected);
}

TEST(StateMachineStarting, SavesFailureBeforeReporting) {
    const StateMachine machine(StartingState{ACTIVATION_42});
    const Transition expected{FailedState{42, ResultCode::NetworkNotFound},
                              {SendToConfigurator{Result{42, ResultCode::NetworkNotFound}}},
                              {FinishWithFailure{}}};
    EXPECT_EQ(machine.on_wifi_finished(ACTIVATION_42, ResultCode::NetworkNotFound), expected);
}

TEST(StateMachineStarting, IgnoresOutcomeOfAnotherActivation) {
    const StateMachine machine(StartingState{ACTIVATION_42});
    EXPECT_EQ(machine.on_wifi_finished({42, PROFILE_B}, std::nullopt), IGNORED);
    EXPECT_EQ(machine.on_wifi_finished({43, PROFILE_A}, std::nullopt), IGNORED);
}

TEST(StateMachineStarting, IgnoresAcknowledge) {
    const StateMachine machine(StartingState{ACTIVATION_42});
    EXPECT_EQ(machine.on_acknowledge(42), IGNORED);
}

// -----------------------------------------------------------------------------
// Cleanup
// -----------------------------------------------------------------------------

TEST(StateMachineCleanup, WaitsForRemovalBeforeAllowingRetries) {
    const StateMachine machine(CleanupState{ACTIVATION_42, ResultCode::Timeout});
    EXPECT_EQ(machine.on_startup(), (Actions{FindWifiOutcome{ACTIVATION_42, ResultCode::Timeout}}));
    EXPECT_EQ(machine.on_get_result(42), replies(Progress{42, ProgressStage::CleaningUp}));
    EXPECT_EQ(machine.on_get_result(43), replies(Error{43, ErrorCode::UnknownAttempt}));
    EXPECT_EQ(machine.on_configure(valid_request(43)), rejected(43, ErrorCode::AttemptActive));
    EXPECT_EQ(machine.on_acknowledge(42), IGNORED);
}

TEST(StateMachineCleanup, OnlyAcceptsConfirmationOfTheOriginalFailure) {
    const StateMachine machine(CleanupState{ACTIVATION_42, ResultCode::Timeout});
    EXPECT_EQ(machine.on_wifi_finished(ACTIVATION_42, std::nullopt), IGNORED);
    EXPECT_EQ(machine.on_wifi_finished(ACTIVATION_42, ResultCode::Interrupted), IGNORED);
    EXPECT_EQ(machine.on_wifi_finished({42, PROFILE_B}, ResultCode::Timeout), IGNORED);
    EXPECT_EQ(machine.on_wifi_unresolved({42, PROFILE_B}), IGNORED);
    EXPECT_EQ(machine.on_cleanup_started(ACTIVATION_42, ResultCode::Interrupted), IGNORED);
    EXPECT_EQ(machine.on_wifi_unresolved(ACTIVATION_42),
              (Transition{std::nullopt, {FinishWithFailure{}}, {}}));
}

TEST(StateMachineStarting, IgnoresStaleCleanupCallbacks) {
    const StateMachine machine(StartingState{ACTIVATION_42});
    EXPECT_EQ(machine.on_cleanup_started({42, PROFILE_B}, ResultCode::Timeout), IGNORED);
    EXPECT_EQ(machine.on_wifi_unresolved({43, PROFILE_A}), IGNORED);
}

// -----------------------------------------------------------------------------
// Configured
// -----------------------------------------------------------------------------

TEST(StateMachineConfigured, ClosesConfiguration) {
    const StateMachine machine(ConfiguredState{42});
    EXPECT_EQ(machine.on_configure(valid_request(43)),
              rejected(43, ErrorCode::ConfigurationClosed));
}

TEST(StateMachineConfigured, ReportsSuccessUntilAcknowledged) {
    const StateMachine machine(ConfiguredState{42});
    EXPECT_EQ(machine.on_get_result(42), replies(Result{42, std::nullopt}));
    EXPECT_EQ(machine.on_get_result(41), replies(Error{41, ErrorCode::UnknownAttempt}));
}

TEST(StateMachineConfigured, SavesCompletionBeforeStopping) {
    const StateMachine machine(ConfiguredState{42});
    const Transition expected{CompletedState{42},
                              {FinishWithSuccess{}},
                              {SendToConfigurator{Error{42, ErrorCode::StorageWriteFailed}}}};
    EXPECT_EQ(machine.on_acknowledge(42), expected);
    EXPECT_EQ(machine.on_acknowledge(41), IGNORED);
}

TEST(StateMachineConfigured, IgnoresWifiOutcome) {
    const StateMachine machine(ConfiguredState{42});
    EXPECT_EQ(machine.on_wifi_finished(ACTIVATION_42, std::nullopt), IGNORED);
}

// -----------------------------------------------------------------------------
// Completed
// -----------------------------------------------------------------------------

TEST(StateMachineCompleted, RejectsEverything) {
    const StateMachine machine(CompletedState{42});
    EXPECT_EQ(machine.on_configure(valid_request(43)),
              rejected(43, ErrorCode::ConfigurationClosed));
    EXPECT_EQ(machine.on_get_result(42), replies(Error{42, ErrorCode::ConfigurationClosed}));
    EXPECT_EQ(machine.on_acknowledge(42), IGNORED);
}

// -----------------------------------------------------------------------------
// Entering a state
// -----------------------------------------------------------------------------

/** Handlers never change the state. Only enter() does. */
TEST(StateMachine, ChangesStateOnlyOnEnter) {
    StateMachine machine(IdleState{});
    const auto transition = machine.on_configure(valid_request(42));
    EXPECT_EQ(machine.state(), State{IdleState{}});

    ASSERT_TRUE(transition.next_state);
    machine.enter(transition.next_state.value_or(IdleState{}));
    EXPECT_EQ(machine.state(), State{StartingState{ACTIVATION_42}});
}

} // namespace
