#include "hop/provisioning/messages.hpp"
#include <gtest/gtest.h>

namespace {

using hop::provisioning::Configure;
using hop::provisioning::Result;
using hop::provisioning::ResultCode;
using hop::wifi::PersonalSecurity;

/** Tell success from failure and compare the credentials byte by byte. */
TEST(Messages, CompareEveryField) {
    const Result success{42, std::nullopt};
    EXPECT_EQ(success, success);
    EXPECT_NE(success, (Result{42, ResultCode::Timeout}));

    const Configure configure{42, {"HOP", "test-pass", PersonalSecurity::Wpa2Wpa3}};
    EXPECT_EQ(configure, configure);
    EXPECT_NE(configure, (Configure{42, {"HOP", "test-word", PersonalSecurity::Wpa2Wpa3}}));
    EXPECT_NE(configure, (Configure{42, {"HOP", "test-pass", PersonalSecurity::Wpa3Only}}));
}

} // namespace
