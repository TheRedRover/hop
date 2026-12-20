#include "provisioning/describe.hpp"
#include <gtest/gtest.h>

using namespace hop::daemon::provisioning;
using hop::daemon::wifi::ActivationId;
using hop::provisioning::Accepted;
using hop::provisioning::Error;
using hop::provisioning::ErrorCode;
using hop::provisioning::Result;
using hop::provisioning::ResultCode;

constexpr ActivationId ACTIVATION{42, {0xAA}};

/** Name each state with its attempt and failure code. */
TEST(Describe, NamesStates) {
    EXPECT_EQ(describe(State{IdleState{}}), "Idle");
    EXPECT_EQ(describe(State{StartingState{ACTIVATION}}), "Starting 42");
    EXPECT_EQ(describe(State{CleanupState{ACTIVATION, ResultCode::Timeout}}), "Cleanup 42 Timeout");
    EXPECT_EQ(describe(State{FailedState{42, ResultCode::Timeout}}), "Failed 42 Timeout");
    EXPECT_EQ(describe(State{CompletedState{7}}), "Completed 7");
}

/** Name each action with the message it sends or the attempt it starts. */
TEST(Describe, NamesActions) {
    EXPECT_EQ(describe(Action{SendToConfigurator{Accepted{42}}}), "send Accepted 42");
    EXPECT_EQ(describe(Action{SendToConfigurator{Result{42, std::nullopt}}}),
              "send Result 42 success");
    EXPECT_EQ(describe(Action{SendToConfigurator{Error{42, ErrorCode::AttemptActive}}}),
              "send Error 42 AttemptActive");
    EXPECT_EQ(describe(Action{StartWifi{ACTIVATION}}), "start Wi-Fi 42");
    EXPECT_EQ(describe(Action{FinishWithFailure{}}), "finish with failure");
}
