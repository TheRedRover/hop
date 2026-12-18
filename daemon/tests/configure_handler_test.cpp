#include "configure_handler.hpp"
#include <gtest/gtest.h>
#include <optional>

namespace {

using hop::ConfigureHandler;
using hop::provisioning::Configure;
using hop::provisioning::GetResult;
using hop::provisioning::Result;
using hop::wifi::PersonalAuth;
using hop::wifi::PersonalSecurity;

/** Confirm the same attempt when a request is accepted. */
TEST(ConfigureHandler, ConfirmsAcceptedAttempt) {
    ConfigureHandler handler;
    const Configure request{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};

    const auto reply = handler.handle_configure(request);

    ASSERT_TRUE(reply);
    EXPECT_EQ(reply->attempt_id, 42u);
}

/** Refuse a new submission while an attempt is active. */
TEST(ConfigureHandler, RejectsConcurrentRequest) {
    ConfigureHandler handler;
    const Configure first{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};
    const Configure second{43, {"other", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};

    ASSERT_TRUE(handler.handle_configure(first));
    EXPECT_FALSE(handler.handle_configure(second));
}

/** Leave the attempt slot available after invalid input. */
TEST(ConfigureHandler, RejectsInvalidCredentials) {
    ConfigureHandler handler;
    const Configure request{42, {"HOP", PersonalAuth{"short", PersonalSecurity::Wpa2Wpa3}}};

    EXPECT_FALSE(handler.handle_configure(request));
    const Configure corrected{43, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};
    const auto reply = handler.handle_configure(corrected);

    ASSERT_TRUE(reply);
    EXPECT_EQ(reply->attempt_id, 43u);
}

/** Keep an active attempt when a completion carries another ID. */
TEST(ConfigureHandler, RejectsMismatchedCompletion) {
    ConfigureHandler handler;
    const Configure request{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};

    EXPECT_FALSE(handler.finish_attempt(Result{42, std::nullopt}));
    ASSERT_TRUE(handler.handle_configure(request));
    EXPECT_FALSE(handler.finish_attempt(Result{43, std::nullopt}));
    EXPECT_FALSE(handler.get_result(GetResult{42}));
    EXPECT_TRUE(handler.finish_attempt(Result{42, std::nullopt}));
}

/** Retain failed outcomes and allow a corrected request with a fresh ID. */
TEST(ConfigureHandler, AllowsNewAttemptAfterFailure) {
    ConfigureHandler handler;
    const Configure first{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};
    const Configure second{43, {"HOP", PersonalAuth{"betterpass", PersonalSecurity::Wpa2Wpa3}}};

    ASSERT_TRUE(handler.handle_configure(first));
    ASSERT_TRUE(handler.finish_attempt(Result{42, 0}));
    EXPECT_FALSE(handler.handle_configure(first));
    ASSERT_TRUE(handler.handle_configure(second));

    const auto previous = handler.get_result(GetResult{42});
    ASSERT_TRUE(previous);
    EXPECT_EQ(previous->attempt_id, 42u);
    EXPECT_EQ(previous->error_code, 0u);
    EXPECT_FALSE(handler.get_result(GetResult{43}));
}

/** Keep successful outcomes available and close configuration writes. */
TEST(ConfigureHandler, ClosesConfigurationAfterSuccess) {
    ConfigureHandler handler;
    const Configure first{42, {"HOP", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};
    const Configure second{43, {"other", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}}};

    ASSERT_TRUE(handler.handle_configure(first));
    ASSERT_TRUE(handler.finish_attempt(Result{42, std::nullopt}));
    EXPECT_FALSE(handler.handle_configure(second));

    const auto outcome = handler.get_result(GetResult{42});
    ASSERT_TRUE(outcome);
    EXPECT_EQ(outcome->attempt_id, 42u);
    EXPECT_FALSE(outcome->error_code);
}

} // namespace
