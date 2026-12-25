#include "hop/provisioning/reply_text.hpp"
#include <gtest/gtest.h>

namespace {

using namespace hop::provisioning;

/** Name each reply, then its attempt ID and any stage or outcome. Idle has neither. */
TEST(ReplyText, NamesEachReplyWithItsAttemptAndDetail) {
    EXPECT_EQ(to_string(Accepted{42}), "accepted 42");
    EXPECT_EQ(to_string(Progress{42, ProgressStage::Connecting}), "progress 42: Connecting");
    EXPECT_EQ(to_string(Result{42, std::nullopt}), "result 42: success");
    EXPECT_EQ(to_string(Result{42, ResultCode::AuthenticationFailed}),
              "result 42: AuthenticationFailed");
    EXPECT_EQ(to_string(Error{42, ErrorCode::UnknownAttempt}), "error 42: UnknownAttempt");
    EXPECT_EQ(to_string(Idle{}), "idle");
}

/** A code from a newer device still produces a readable line. */
TEST(ReplyText, NamesUnknownCodes) {
    EXPECT_EQ(to_string(Result{7, ResultCode{99}}), "result 7: Unknown");
}

} // namespace
