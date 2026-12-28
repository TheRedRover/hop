#include "hop/provisioning/codes.hpp"
#include <gtest/gtest.h>

using hop::provisioning::ErrorCode;
using hop::provisioning::ProgressStage;
using hop::provisioning::ResultCode;

/** Use readable names in diagnostics, including for codes from a newer peer. */
TEST(Codes, FormatsKnownAndUnknownCodes) {
    EXPECT_EQ(to_string(ProgressStage::Connecting), "Connecting");
    EXPECT_EQ(to_string(static_cast<ProgressStage>(0)), "Unknown");

    EXPECT_EQ(to_string(ResultCode::Interrupted), "Interrupted");
    EXPECT_EQ(to_string(ResultCode::NetworkNotFound), "NetworkNotFound");
    EXPECT_EQ(to_string(ResultCode::NoAddress), "NoAddress");
    EXPECT_EQ(to_string(ResultCode::Timeout), "Timeout");
    EXPECT_EQ(to_string(ResultCode::ConnectionFailed), "ConnectionFailed");
    EXPECT_EQ(to_string(ResultCode::AuthenticationFailed), "AuthenticationFailed");
    EXPECT_EQ(to_string(static_cast<ResultCode>(0)), "Unknown");

    EXPECT_EQ(to_string(ErrorCode::InvalidCredentials), "InvalidCredentials");
    EXPECT_EQ(to_string(ErrorCode::AttemptActive), "AttemptActive");
    EXPECT_EQ(to_string(ErrorCode::AttemptAlreadyCompleted), "AttemptAlreadyCompleted");
    EXPECT_EQ(to_string(ErrorCode::ConfigurationClosed), "ConfigurationClosed");
    EXPECT_EQ(to_string(static_cast<ErrorCode>(0)), "Unknown");
}
