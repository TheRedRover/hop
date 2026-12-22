#include "provisioning/state_machine.hpp"
#include <gtest/gtest.h>

namespace {

using namespace hop::daemon::provisioning;

// Messages the state machine replies with.
using hop::provisioning::Accepted;
using hop::provisioning::AttemptId;
using hop::provisioning::Error;
using hop::provisioning::Progress;
using hop::provisioning::Reply;
using hop::provisioning::Result;

// Codes inside those messages.
using hop::provisioning::ErrorCode;
using hop::provisioning::ProgressStage;
using hop::provisioning::ResultCode;

/** A Configure whose credentials passed validation. */
ConfigureRequest valid_request(AttemptId id) {
    return {id, true};
}

/** A Configure whose credentials failed validation. */
ConfigureRequest invalid_request(AttemptId id) {
    return {id, false};
}

/** Reply with an error and do nothing else. */
Decision rejected(AttemptId id, ErrorCode code) {
    return {Error{id, code}, Effect::None};
}

/** Neither a reply nor an effect. */
const Decision IGNORED{};

// Idle

/** The first valid Configure enters Starting and starts Wi-Fi. */
TEST(StateMachineIdle, AcceptsValidConfigure) {
    StateMachine machine(IdleState{});
    const Decision expected{Accepted{42}, Effect::StartWifi};

    EXPECT_EQ(machine.on_configure(valid_request(42)), expected);
    EXPECT_EQ(machine.state(), State{StartingState{42}});
}

/** Invalid credentials never reach Wi-Fi. */
TEST(StateMachineIdle, RejectsInvalidCredentials) {
    StateMachine machine(IdleState{});

    EXPECT_EQ(machine.on_configure(invalid_request(42)),
              rejected(42, ErrorCode::InvalidCredentials));
    EXPECT_EQ(machine.state(), State{IdleState{}});
}

/** Without an attempt there is nothing to report. */
TEST(StateMachineIdle, KnowsNoAttempt) {
    const StateMachine machine(IdleState{});
    EXPECT_EQ(machine.on_get_result(42), Reply(Error{42, ErrorCode::UnknownAttempt}));
}

/** Nothing to acknowledge and no Wi-Fi running. */
TEST(StateMachineIdle, IgnoresAcknowledgeAndWifiOutcome) {
    StateMachine machine(IdleState{});

    EXPECT_EQ(machine.on_acknowledge(42), IGNORED);
    EXPECT_EQ(machine.on_wifi_finished(42, std::nullopt), IGNORED);
    EXPECT_EQ(machine.state(), State{IdleState{}});
}

// Failed

/** After a failure, the configurator can retry with a new attempt ID. */
TEST(StateMachineFailed, AcceptsRetryWithNewId) {
    StateMachine machine(FailedState{41, ResultCode::AuthenticationFailed});
    const Decision expected{Accepted{42}, Effect::StartWifi};

    EXPECT_EQ(machine.on_configure(valid_request(42)), expected);
    EXPECT_EQ(machine.state(), State{StartingState{42}});
}

/** The failed attempt ID cannot start Wi-Fi again. */
TEST(StateMachineFailed, RejectsReusedId) {
    const FailedState failed{41, ResultCode::AuthenticationFailed};
    StateMachine machine(failed);

    EXPECT_EQ(machine.on_configure(valid_request(41)),
              rejected(41, ErrorCode::AttemptAlreadyCompleted));
    EXPECT_EQ(machine.state(), State{failed});
}

/** Invalid credentials are reported first, even with a reused ID. */
TEST(StateMachineFailed, ReportsInvalidCredentialsFirst) {
    StateMachine machine(FailedState{41, ResultCode::AuthenticationFailed});

    EXPECT_EQ(machine.on_configure(invalid_request(42)),
              rejected(42, ErrorCode::InvalidCredentials));
    EXPECT_EQ(machine.on_configure(invalid_request(41)),
              rejected(41, ErrorCode::InvalidCredentials));
}

/** Only the latest failure is remembered. */
TEST(StateMachineFailed, ReportsTheLatestFailure) {
    const StateMachine machine(FailedState{41, ResultCode::AuthenticationFailed});
    EXPECT_EQ(machine.on_get_result(41), Reply(Result{41, ResultCode::AuthenticationFailed}));
    EXPECT_EQ(machine.on_get_result(40), Reply(Error{40, ErrorCode::UnknownAttempt}));
}

/** A failure cannot be acknowledged as a success. */
TEST(StateMachineFailed, IgnoresAcknowledge) {
    const StateMachine machine(FailedState{41, ResultCode::AuthenticationFailed});
    EXPECT_EQ(machine.on_acknowledge(41), IGNORED);
}

// Starting

/** One attempt runs at a time. */
TEST(StateMachineStarting, RejectsEveryConfigure) {
    StateMachine machine(StartingState{42});

    EXPECT_EQ(machine.on_configure(valid_request(42)), rejected(42, ErrorCode::AttemptActive));
    EXPECT_EQ(machine.on_configure(valid_request(43)), rejected(43, ErrorCode::AttemptActive));
    EXPECT_EQ(machine.on_configure(invalid_request(43)), rejected(43, ErrorCode::AttemptActive));
    EXPECT_EQ(machine.state(), State{StartingState{42}});
}

/** The running attempt reports progress. */
TEST(StateMachineStarting, ReportsProgress) {
    const StateMachine machine(StartingState{42});
    EXPECT_EQ(machine.on_get_result(42), Reply(Progress{42, ProgressStage::Connecting}));
    EXPECT_EQ(machine.on_get_result(41), Reply(Error{41, ErrorCode::UnknownAttempt}));
}

/** Success enters Configured and waits for the acknowledgement. */
TEST(StateMachineStarting, RecordsSuccess) {
    StateMachine machine(StartingState{42});
    const Decision expected{Result{42, std::nullopt}, Effect::None};

    EXPECT_EQ(machine.on_wifi_finished(42, std::nullopt), expected);
    EXPECT_EQ(machine.state(), State{ConfiguredState{42}});
}

/** Failure enters Failed, which allows a retry. */
TEST(StateMachineStarting, RecordsFailure) {
    StateMachine machine(StartingState{42});
    const Decision expected{Result{42, ResultCode::NetworkNotFound}, Effect::None};
    const FailedState failed{42, ResultCode::NetworkNotFound};

    EXPECT_EQ(machine.on_wifi_finished(42, ResultCode::NetworkNotFound), expected);
    EXPECT_EQ(machine.state(), State{failed});
}

/** A late outcome of another attempt changes nothing. */
TEST(StateMachineStarting, IgnoresOutcomeOfAnotherAttempt) {
    StateMachine machine(StartingState{42});

    EXPECT_EQ(machine.on_wifi_finished(43, std::nullopt), IGNORED);
    EXPECT_EQ(machine.state(), State{StartingState{42}});
}

/** There is no success to acknowledge yet. */
TEST(StateMachineStarting, IgnoresAcknowledge) {
    const StateMachine machine(StartingState{42});
    EXPECT_EQ(machine.on_acknowledge(42), IGNORED);
}

// Configured

/** After success, no Configure can replace the network. */
TEST(StateMachineConfigured, ClosesConfiguration) {
    StateMachine machine(ConfiguredState{42});

    EXPECT_EQ(machine.on_configure(valid_request(43)),
              rejected(43, ErrorCode::ConfigurationClosed));
    EXPECT_EQ(machine.on_configure(invalid_request(43)),
              rejected(43, ErrorCode::ConfigurationClosed));
    EXPECT_EQ(machine.state(), State{ConfiguredState{42}});
}

/** The configurator can fetch the success again, for example after a reconnect. */
TEST(StateMachineConfigured, ReportsSuccessUntilAcknowledged) {
    const StateMachine machine(ConfiguredState{42});
    EXPECT_EQ(machine.on_get_result(42), Reply(Result{42, std::nullopt}));
    EXPECT_EQ(machine.on_get_result(41), Reply(Error{41, ErrorCode::UnknownAttempt}));
}

/** Only the acknowledgement of the successful attempt closes setup. */
TEST(StateMachineConfigured, CompletesOnMatchingAcknowledge) {
    const StateMachine machine(ConfiguredState{42});
    const Decision expected{std::nullopt, Effect::CompleteSetup};

    EXPECT_EQ(machine.on_acknowledge(42), expected);
    EXPECT_EQ(machine.on_acknowledge(41), IGNORED);
}

/** Wi-Fi is no longer running. */
TEST(StateMachineConfigured, IgnoresWifiOutcome) {
    StateMachine machine(ConfiguredState{42});

    EXPECT_EQ(machine.on_wifi_finished(42, std::nullopt), IGNORED);
    EXPECT_EQ(machine.state(), State{ConfiguredState{42}});
}

// Logs

/** Name the state with its attempt ID and failure code. */
TEST(StateMachineLog, DescribesStates) {
    EXPECT_EQ(to_string(State{IdleState{}}), "Idle");
    EXPECT_EQ(to_string(State{StartingState{42}}), "Starting 42");
    EXPECT_EQ(to_string(State{ConfiguredState{42}}), "Configured 42");

    const FailedState failed{42, ResultCode::Timeout};
    EXPECT_EQ(to_string(State{failed}), "Failed 42 Timeout");
}

// A whole attempt

/** A failed attempt, a retry and a success, as a configurator would drive them. */
TEST(StateMachine, RetriesAfterFailureAndCompletes) {
    StateMachine machine;
    const FailedState failed{1, ResultCode::AuthenticationFailed};

    EXPECT_EQ(machine.on_configure(valid_request(1)).effect, Effect::StartWifi);
    EXPECT_EQ(machine.on_wifi_finished(1, ResultCode::AuthenticationFailed).effect, Effect::None);
    EXPECT_EQ(machine.state(), State{failed});

    EXPECT_EQ(machine.on_configure(valid_request(2)).effect, Effect::StartWifi);
    EXPECT_EQ(machine.on_wifi_finished(2, std::nullopt).effect, Effect::None);
    EXPECT_EQ(machine.on_acknowledge(2).effect, Effect::CompleteSetup);
    EXPECT_EQ(machine.state(), State{ConfiguredState{2}});
}

} // namespace
