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

/** Decode the hex digits into the 32 key bytes, in either case. */
TEST(SetupSecret, ParsesIntoKeyBytes) {
    const auto secret = hop::security::parse_setup_secret(
        "000102030405060708090a0b0c0d0e0f101112131415161718191A1B1C1D1E1F");
    ASSERT_TRUE(secret);

    const auto bytes = secret->bytes();
    ASSERT_EQ(bytes.size(), hop::security::SETUP_SECRET_LENGTH);
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        EXPECT_EQ(bytes[i], i) << i;
    }
}

/** Return no key for text that is not a setup secret. */
TEST(SetupSecret, ParsesNothingFromInvalidText) {
    EXPECT_FALSE(hop::security::parse_setup_secret(std::string(63, 'a')));
    EXPECT_FALSE(hop::security::parse_setup_secret(std::string(63, 'a') + 'G'));
}
