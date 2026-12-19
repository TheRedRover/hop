#include "provisioning/machine.hpp"
#include "hop/provisioning/error_code.hpp"
#include <gtest/gtest.h>

namespace {

using namespace hop::daemon;
using hop::ActivationId;
using hop::ConnectionUuid;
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
Actions replies(hop::provisioning::Message message) {
    return {SendToConfigurator{std::move(message)}};
}

/** A transition that only replies and keeps the state. */
Transition reply_only(hop::provisioning::Message message) {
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

TEST(ProvisioningMachineIdle, AcceptsValidConfigure) {
    const ProvisioningMachine machine(IdleState{});
    EXPECT_EQ(machine.on_configure(valid_request(42)), accepted(ACTIVATION_42));
}

TEST(ProvisioningMachineIdle, RejectsInvalidCredentials) {
    const ProvisioningMachine machine(IdleState{});
    EXPECT_EQ(machine.on_configure(invalid_request(42)),
              rejected(42, ErrorCode::InvalidCredentials));
}

TEST(ProvisioningMachineIdle, KnowsNoAttempt) {
    const ProvisioningMachine machine(IdleState{});
    EXPECT_EQ(machine.on_get_result(42), replies(Error{42, ErrorCode::UnknownAttempt}));
}

TEST(ProvisioningMachineIdle, IgnoresAcknowledgeAndWifiOutcome) {
    const ProvisioningMachine machine(IdleState{});
    EXPECT_EQ(machine.on_acknowledge(42), IGNORED);
    EXPECT_EQ(machine.on_wifi_finished(ACTIVATION_42, std::nullopt), IGNORED);
    EXPECT_EQ(machine.on_startup(), Actions{});
}

// -----------------------------------------------------------------------------
// Failed
// -----------------------------------------------------------------------------

TEST(ProvisioningMachineFailed, AcceptsRetryWithFreshId) {
    const ProvisioningMachine machine(FailedState{41, ResultCode::AuthenticationFailed});
    EXPECT_EQ(machine.on_configure(valid_request(42)), accepted(ACTIVATION_42));
}

TEST(ProvisioningMachineFailed, RejectsReusedIdAndInvalidCredentials) {
    const ProvisioningMachine machine(FailedState{41, ResultCode::AuthenticationFailed});
    EXPECT_EQ(machine.on_configure(valid_request(41)),
              rejected(41, ErrorCode::AttemptAlreadyCompleted));
    EXPECT_EQ(machine.on_configure(invalid_request(42)),
              rejected(42, ErrorCode::InvalidCredentials));
}

TEST(ProvisioningMachineFailed, ReportsOnlyTheLatestFailure) {
    const ProvisioningMachine machine(FailedState{41, ResultCode::AuthenticationFailed});
    EXPECT_EQ(machine.on_get_result(41), replies(Result{41, ResultCode::AuthenticationFailed}));
    EXPECT_EQ(machine.on_get_result(40), replies(Error{40, ErrorCode::UnknownAttempt}));
}

TEST(ProvisioningMachineFailed, IgnoresAcknowledge) {
    const ProvisioningMachine machine(FailedState{41, ResultCode::AuthenticationFailed});
    EXPECT_EQ(machine.on_acknowledge(41), IGNORED);
}

// -----------------------------------------------------------------------------
// Starting
// -----------------------------------------------------------------------------

TEST(ProvisioningMachineStarting, RecoversWifiAfterRestart) {
    const ProvisioningMachine machine(StartingState{ACTIVATION_42});
    EXPECT_EQ(machine.on_startup(), (Actions{RecoverWifi{ACTIVATION_42}}));
}

TEST(ProvisioningMachineStarting, RejectsEveryConfigure) {
    const ProvisioningMachine machine(StartingState{ACTIVATION_42});
    EXPECT_EQ(machine.on_configure(valid_request(42)), rejected(42, ErrorCode::AttemptActive));
    EXPECT_EQ(machine.on_configure(valid_request(43)), rejected(43, ErrorCode::AttemptActive));
    EXPECT_EQ(machine.on_configure(invalid_request(43)), rejected(43, ErrorCode::AttemptActive));
}

TEST(ProvisioningMachineStarting, ReportsProgressForActiveAttempt) {
    const ProvisioningMachine machine(StartingState{ACTIVATION_42});
    EXPECT_EQ(machine.on_get_result(42), replies(Progress{42, ProgressStage::Connecting}));
    EXPECT_EQ(machine.on_get_result(41), replies(Error{41, ErrorCode::UnknownAttempt}));
}

TEST(ProvisioningMachineStarting, SavesSuccessBeforeReporting) {
    const ProvisioningMachine machine(StartingState{ACTIVATION_42});
    const Transition expected{
        ConfiguredState{42}, {SendToConfigurator{Result{42, std::nullopt}}}, {FinishWithFailure{}}};
    EXPECT_EQ(machine.on_wifi_finished(ACTIVATION_42, std::nullopt), expected);
}

TEST(ProvisioningMachineStarting, SavesFailureBeforeReporting) {
    const ProvisioningMachine machine(StartingState{ACTIVATION_42});
    const Transition expected{FailedState{42, ResultCode::NetworkNotFound},
                              {SendToConfigurator{Result{42, ResultCode::NetworkNotFound}}},
                              {FinishWithFailure{}}};
    EXPECT_EQ(machine.on_wifi_finished(ACTIVATION_42, ResultCode::NetworkNotFound), expected);
}

TEST(ProvisioningMachineStarting, IgnoresOutcomeOfAnotherActivation) {
    const ProvisioningMachine machine(StartingState{ACTIVATION_42});
    EXPECT_EQ(machine.on_wifi_finished({42, PROFILE_B}, std::nullopt), IGNORED);
    EXPECT_EQ(machine.on_wifi_finished({43, PROFILE_A}, std::nullopt), IGNORED);
}

TEST(ProvisioningMachineStarting, IgnoresAcknowledge) {
    const ProvisioningMachine machine(StartingState{ACTIVATION_42});
    EXPECT_EQ(machine.on_acknowledge(42), IGNORED);
}

// -----------------------------------------------------------------------------
// Configured
// -----------------------------------------------------------------------------

TEST(ProvisioningMachineConfigured, ClosesConfiguration) {
    const ProvisioningMachine machine(ConfiguredState{42});
    EXPECT_EQ(machine.on_configure(valid_request(43)),
              rejected(43, ErrorCode::ConfigurationClosed));
}

TEST(ProvisioningMachineConfigured, ReportsSuccessUntilAcknowledged) {
    const ProvisioningMachine machine(ConfiguredState{42});
    EXPECT_EQ(machine.on_get_result(42), replies(Result{42, std::nullopt}));
    EXPECT_EQ(machine.on_get_result(41), replies(Error{41, ErrorCode::UnknownAttempt}));
}

TEST(ProvisioningMachineConfigured, SavesCompletionBeforeStopping) {
    const ProvisioningMachine machine(ConfiguredState{42});
    const Transition expected{CompletedState{42},
                              {FinishWithSuccess{}},
                              {SendToConfigurator{Error{42, ErrorCode::StorageWriteFailed}}}};
    EXPECT_EQ(machine.on_acknowledge(42), expected);
    EXPECT_EQ(machine.on_acknowledge(41), IGNORED);
}

TEST(ProvisioningMachineConfigured, IgnoresWifiOutcome) {
    const ProvisioningMachine machine(ConfiguredState{42});
    EXPECT_EQ(machine.on_wifi_finished(ACTIVATION_42, std::nullopt), IGNORED);
}

// -----------------------------------------------------------------------------
// Completed
// -----------------------------------------------------------------------------

TEST(ProvisioningMachineCompleted, RejectsEverything) {
    const ProvisioningMachine machine(CompletedState{42});
    EXPECT_EQ(machine.on_configure(valid_request(43)),
              rejected(43, ErrorCode::ConfigurationClosed));
    EXPECT_EQ(machine.on_get_result(42), replies(Error{42, ErrorCode::ConfigurationClosed}));
    EXPECT_EQ(machine.on_acknowledge(42), IGNORED);
}

// -----------------------------------------------------------------------------
// Entering a state
// -----------------------------------------------------------------------------

/** Handlers never change the state. Only enter() does. */
TEST(ProvisioningMachine, ChangesStateOnlyOnEnter) {
    ProvisioningMachine machine(IdleState{});
    const auto transition = machine.on_configure(valid_request(42));
    EXPECT_EQ(machine.state(), ProvisioningState{IdleState{}});

    machine.enter(*transition.next_state);
    EXPECT_EQ(machine.state(), ProvisioningState{StartingState{ACTIVATION_42}});
}

} // namespace
