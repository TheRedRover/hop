#include "hop/provisioning/codes.hpp"
#include <gtest/gtest.h>

using hop::provisioning::ErrorCode;
using hop::provisioning::ProgressStage;
using hop::provisioning::ResultCode;

/** Use readable names in diagnostics, including for codes from a newer peer. */
TEST(Codes, FormatsKnownAndUnknownCodes) {
    // A fixed underlying type makes every 64-bit value a valid enum value, so the casts are safe.
    // NOLINTBEGIN(clang-analyzer-optin.core.EnumCastOutOfRange)
    EXPECT_EQ(to_string(ProgressStage::Connecting), "Connecting");
    EXPECT_EQ(to_string(static_cast<ProgressStage>(0)), "Unknown");

    EXPECT_EQ(to_string(ResultCode::AuthenticationFailed), "AuthenticationFailed");
    EXPECT_EQ(to_string(static_cast<ResultCode>(0)), "Unknown");

    EXPECT_EQ(to_string(ErrorCode::UnknownAttempt), "UnknownAttempt");
    EXPECT_EQ(to_string(static_cast<ErrorCode>(0)), "Unknown");
    // NOLINTEND(clang-analyzer-optin.core.EnumCastOutOfRange)
}
