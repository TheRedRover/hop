#include "provisioning/state_machine.hpp"
#include "hop/provisioning/error_code.hpp"
#include <gtest/gtest.h>

namespace {

using namespace hop::daemon::provisioning;
using hop::provisioning::Accepted;
using hop::provisioning::AttemptId;
using hop::provisioning::Error;
using hop::provisioning::ErrorCode;
using hop::provisioning::Progress;
using hop::provisioning::ProgressStage;
using hop::provisioning::Reply;
using hop::provisioning::Result;
using hop::provisioning::ResultCode;

ConfigureRequest valid_request(AttemptId id) {
    return {id, true};
}

ConfigureRequest invalid_request(AttemptId id) {
    return {id, false};
}

/** A rejection keeps the current state and has no effect beyond the reply. */
Transition rejected(AttemptId id, ErrorCode code) {
    return {std::nullopt, Error{id, code}};
}

/** An accepted attempt must enter Starting and request Wi-Fi activation. */
Transition accepted(AttemptId id) {
    return {StartingState{id}, Accepted{id}, Effect::StartWifi};
}

const Transition IGNORED{};

// -----------------------------------------------------------------------------
// Idle
// -----------------------------------------------------------------------------

TEST(StateMachineIdle, AcceptsValidConfigure) {
    const StateMachine machine(IdleState{});
    EXPECT_EQ(machine.on_configure(valid_request(42)), accepted(42));
}

TEST(StateMachineIdle, RejectsInvalidCredentials) {
    const StateMachine machine(IdleState{});
    EXPECT_EQ(machine.on_configure(invalid_request(42)),
              rejected(42, ErrorCode::InvalidCredentials));
}

TEST(StateMachineIdle, KnowsNoAttempt) {
    const StateMachine machine(IdleState{});
    EXPECT_EQ(machine.on_get_result(42), Reply(Error{42, ErrorCode::UnknownAttempt}));
}

TEST(StateMachineIdle, IgnoresAcknowledgeAndWifiOutcome) {
    const StateMachine machine(IdleState{});
    EXPECT_EQ(machine.on_acknowledge(42), IGNORED);
    EXPECT_EQ(machine.on_wifi_finished(42, std::nullopt), IGNORED);
}

// -----------------------------------------------------------------------------
// Failed
// -----------------------------------------------------------------------------

TEST(StateMachineFailed, AcceptsRetryWithFreshId) {
    const StateMachine machine(FailedState{41, ResultCode::AuthenticationFailed});
    EXPECT_EQ(machine.on_configure(valid_request(42)), accepted(42));
}

TEST(StateMachineFailed, RejectsReusedIdAndInvalidCredentials) {
    const StateMachine machine(FailedState{41, ResultCode::AuthenticationFailed});
    EXPECT_EQ(machine.on_configure(valid_request(41)),
              rejected(41, ErrorCode::AttemptAlreadyCompleted));
    EXPECT_EQ(machine.on_configure(invalid_request(42)),
              rejected(42, ErrorCode::InvalidCredentials));
}

TEST(StateMachineFailed, InvalidCredentialsTakePriorityOverReusedId) {
    const StateMachine machine(FailedState{41, ResultCode::AuthenticationFailed});
    EXPECT_EQ(machine.on_configure(invalid_request(41)),
              rejected(41, ErrorCode::InvalidCredentials));
}

TEST(StateMachineFailed, ReportsOnlyTheLatestFailure) {
    const StateMachine machine(FailedState{41, ResultCode::AuthenticationFailed});
    EXPECT_EQ(machine.on_get_result(41), Reply(Result{41, ResultCode::AuthenticationFailed}));
    EXPECT_EQ(machine.on_get_result(40), Reply(Error{40, ErrorCode::UnknownAttempt}));
}

TEST(StateMachineFailed, IgnoresAcknowledge) {
    const StateMachine machine(FailedState{41, ResultCode::AuthenticationFailed});
    EXPECT_EQ(machine.on_acknowledge(41), IGNORED);
}

// -----------------------------------------------------------------------------
// Starting
// -----------------------------------------------------------------------------

TEST(StateMachineStarting, RejectsEveryConfigure) {
    const StateMachine machine(StartingState{42});
    EXPECT_EQ(machine.on_configure(valid_request(42)), rejected(42, ErrorCode::AttemptActive));
    EXPECT_EQ(machine.on_configure(valid_request(43)), rejected(43, ErrorCode::AttemptActive));
    EXPECT_EQ(machine.on_configure(invalid_request(43)), rejected(43, ErrorCode::AttemptActive));
}

TEST(StateMachineStarting, ReportsProgressForActiveAttempt) {
    const StateMachine machine(StartingState{42});
    EXPECT_EQ(machine.on_get_result(42), Reply(Progress{42, ProgressStage::Connecting}));
    EXPECT_EQ(machine.on_get_result(41), Reply(Error{41, ErrorCode::UnknownAttempt}));
}

TEST(StateMachineStarting, ReportsSuccessAndWaitsForAcknowledgement) {
    const StateMachine machine(StartingState{42});
    const Transition expected{ConfiguredState{42}, Result{42, std::nullopt}};
    EXPECT_EQ(machine.on_wifi_finished(42, std::nullopt), expected);
}

TEST(StateMachineStarting, ReportsFailureAndAllowsRetry) {
    const StateMachine machine(StartingState{42});
    const Transition expected{FailedState{42, ResultCode::NetworkNotFound},
                              Result{42, ResultCode::NetworkNotFound}};
    EXPECT_EQ(machine.on_wifi_finished(42, ResultCode::NetworkNotFound), expected);
}

TEST(StateMachineStarting, IgnoresOutcomeOfAnotherAttempt) {
    const StateMachine machine(StartingState{42});
    EXPECT_EQ(machine.on_wifi_finished(43, std::nullopt), IGNORED);
}

TEST(StateMachineStarting, IgnoresAcknowledge) {
    const StateMachine machine(StartingState{42});
    EXPECT_EQ(machine.on_acknowledge(42), IGNORED);
}

// -----------------------------------------------------------------------------
// Configured
// -----------------------------------------------------------------------------

TEST(StateMachineConfigured, ClosesConfiguration) {
    const StateMachine machine(ConfiguredState{42});
    EXPECT_EQ(machine.on_configure(valid_request(43)),
              rejected(43, ErrorCode::ConfigurationClosed));
    EXPECT_EQ(machine.on_configure(invalid_request(43)),
              rejected(43, ErrorCode::ConfigurationClosed));
}

TEST(StateMachineConfigured, ReportsSuccessUntilAcknowledged) {
    const StateMachine machine(ConfiguredState{42});
    EXPECT_EQ(machine.on_get_result(42), Reply(Result{42, std::nullopt}));
    EXPECT_EQ(machine.on_get_result(41), Reply(Error{41, ErrorCode::UnknownAttempt}));
}

TEST(StateMachineConfigured, CompletesOnlyOnMatchingAcknowledgement) {
    const StateMachine machine(ConfiguredState{42});
    const Transition expected{CompletedState{42}, std::nullopt, Effect::CompleteSetup};
    EXPECT_EQ(machine.on_acknowledge(42), expected);
    EXPECT_EQ(machine.on_acknowledge(41), IGNORED);
}

TEST(StateMachineConfigured, IgnoresWifiOutcome) {
    const StateMachine machine(ConfiguredState{42});
    EXPECT_EQ(machine.on_wifi_finished(42, std::nullopt), IGNORED);
}

// -----------------------------------------------------------------------------
// Completed
// -----------------------------------------------------------------------------

TEST(StateMachineCompleted, RejectsEverything) {
    const StateMachine machine(CompletedState{42});
    EXPECT_EQ(machine.on_configure(valid_request(43)),
              rejected(43, ErrorCode::ConfigurationClosed));
    EXPECT_EQ(machine.on_configure(invalid_request(43)),
              rejected(43, ErrorCode::ConfigurationClosed));
    EXPECT_EQ(machine.on_get_result(42), Reply(Error{42, ErrorCode::ConfigurationClosed}));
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
    EXPECT_EQ(machine.state(), State{StartingState{42}});
}

} // namespace
