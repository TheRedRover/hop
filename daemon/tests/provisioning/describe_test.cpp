#include "provisioning/describe.hpp"
#include <gtest/gtest.h>

using namespace hop::daemon::provisioning;
using hop::provisioning::ResultCode;

/** Include the attempt ID and failure code when the state carries them. */
TEST(Describe, NamesStates) {
    EXPECT_EQ(describe(State{IdleState{}}), "Idle");
    EXPECT_EQ(describe(State{StartingState{42}}), "Starting 42");
    EXPECT_EQ(describe(State{FailedState{42, ResultCode::Timeout}}), "Failed 42 Timeout");
    EXPECT_EQ(describe(State{CompletedState{7}}), "Completed 7");
}
