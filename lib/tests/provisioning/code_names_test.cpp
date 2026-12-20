#include "hop/provisioning/error_code.hpp"
#include "hop/provisioning/progress_stage.hpp"
#include "hop/provisioning/result_code.hpp"
#include <gtest/gtest.h>

using hop::provisioning::ErrorCode;
using hop::provisioning::ProgressStage;
using hop::provisioning::ResultCode;

/** Use readable names in diagnostics, including for codes from a newer peer. */
TEST(CodeNames, FormatsKnownAndUnknownCodes) {
    EXPECT_EQ(to_string(ResultCode::AuthenticationFailed), "AuthenticationFailed");
    EXPECT_EQ(to_string(static_cast<ResultCode>(0)), "Unknown");

    EXPECT_EQ(to_string(ErrorCode::StorageWriteFailed), "StorageWriteFailed");
    EXPECT_EQ(to_string(static_cast<ErrorCode>(0)), "Unknown");

    EXPECT_EQ(to_string(ProgressStage::CleaningUp), "CleaningUp");
    EXPECT_EQ(to_string(ProgressStage::ObtainingAddress), "ObtainingAddress");
    EXPECT_EQ(to_string(static_cast<ProgressStage>(0)), "Unknown");
}
