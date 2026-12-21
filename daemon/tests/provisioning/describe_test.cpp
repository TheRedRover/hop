#include "provisioning/describe.hpp"
#include <gtest/gtest.h>

using namespace hop::daemon::provisioning;
using hop::provisioning::Accepted;
using hop::provisioning::Error;
using hop::provisioning::ErrorCode;
using hop::provisioning::Progress;
using hop::provisioning::ProgressStage;
using hop::provisioning::Result;
using hop::provisioning::ResultCode;

/** Include the attempt ID and failure code when the state carries them. */
TEST(Describe, NamesStates) {
    EXPECT_EQ(describe(State{IdleState{}}), "Idle");
    EXPECT_EQ(describe(State{StartingState{42}}), "Starting 42");
    EXPECT_EQ(describe(State{FailedState{42, ResultCode::Timeout}}), "Failed 42 Timeout");
    EXPECT_EQ(describe(State{CompletedState{7}}), "Completed 7");
}

/** Log the attempt ID and the stage or outcome carried by each reply. */
TEST(Describe, NamesReplies) {
    EXPECT_EQ(describe(Accepted{42}), "Accepted 42");
    EXPECT_EQ(describe(Progress{42, ProgressStage::Connecting}), "Progress 42 Connecting");
    EXPECT_EQ(describe(Result{42, std::nullopt}), "Result 42 success");
    EXPECT_EQ(describe(Result{42, ResultCode::Timeout}), "Result 42 Timeout");
    EXPECT_EQ(describe(Error{42, ErrorCode::AttemptActive}), "Error 42 AttemptActive");
}
