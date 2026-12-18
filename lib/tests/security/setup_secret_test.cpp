#include "hop/security/setup_secret.hpp"
#include <gtest/gtest.h>
#include <string>

static_assert(hop::security::is_valid_setup_secret_format(
    "0123456789abcdef0123456789ABCDEF0123456789abcdef0123456789ABCDEF"));
static_assert(!hop::security::is_valid_setup_secret_format(""));

/** Accept a 32-byte secret encoded as 64 hex digits. */
TEST(SetupSecret, AcceptsHexEncoding) {
    EXPECT_TRUE(hop::security::is_valid_setup_secret_format(
        "0123456789abcdef0123456789ABCDEF0123456789abcdef0123456789ABCDEF"));
}

/** Require exactly 64 characters. */
TEST(SetupSecret, RejectsWrongLength) {
    EXPECT_FALSE(hop::security::is_valid_setup_secret_format(std::string(63, 'a')));
    EXPECT_FALSE(hop::security::is_valid_setup_secret_format(std::string(65, 'a')));
}

/** Reject non-hex characters even when the length is correct. */
TEST(SetupSecret, RejectsNonHexDigit) {
    EXPECT_FALSE(hop::security::is_valid_setup_secret_format(std::string(63, 'a') + 'G'));
}
