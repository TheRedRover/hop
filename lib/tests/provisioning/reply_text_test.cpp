#include "hop/provisioning/reply_text.hpp"
#include <gtest/gtest.h>

using hop::provisioning::Accepted;
using hop::provisioning::Error;
using hop::provisioning::ErrorCode;
using hop::provisioning::Progress;
using hop::provisioning::ProgressStage;
using hop::provisioning::Result;
using hop::provisioning::ResultCode;
using hop::provisioning::to_string;

/** hop-cli prints these lines, so its help text documents the same format. */
TEST(ReplyText, NamesEachReplyWithItsAttemptAndDetail) {
    EXPECT_EQ(to_string(Accepted{42}), "accepted 42");
    EXPECT_EQ(to_string(Progress{42, ProgressStage::Connecting}), "progress 42: Connecting");
    EXPECT_EQ(to_string(Result{42, std::nullopt}), "result 42: success");
    EXPECT_EQ(to_string(Result{42, ResultCode::AuthenticationFailed}),
              "result 42: AuthenticationFailed");
    EXPECT_EQ(to_string(Error{42, ErrorCode::UnknownAttempt}), "error 42: UnknownAttempt");
}

/** A code from a newer device still produces a readable line. */
TEST(ReplyText, NamesUnknownCodes) {
    EXPECT_EQ(to_string(Result{7, static_cast<ResultCode>(99)}), "result 7: Unknown");
}
