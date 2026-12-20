#include "hop/security/setup_secret.hpp"
#include <cerrno>
#include <filesystem>
#include <fstream>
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

/** Read the secret from the first line of a file, with or without a newline. */
TEST(SetupSecret, ReadsTheFirstLineOfAFile) {
    const auto path = std::filesystem::path(testing::TempDir()) / "setup-secret";
    const std::string hex = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";

    for (const std::string& content : {hex, hex + "\n", hex + "\r\n"}) {
        std::ofstream(path) << content;
        int error = 1;
        const auto secret = hop::security::read_setup_secret(path.c_str(), error);
        ASSERT_TRUE(secret);
        EXPECT_EQ(error, 0);
        EXPECT_EQ(secret->bytes()[31], 0x1F);
    }

    std::filesystem::remove(path);
}

/** Tell a missing file from a file that holds no secret. */
TEST(SetupSecret, ReportsWhyAFileHoldsNoSecret) {
    const auto path = std::filesystem::path(testing::TempDir()) / "setup-secret";
    int error = 0;

    std::filesystem::remove(path);
    EXPECT_FALSE(hop::security::read_setup_secret(path.c_str(), error));
    EXPECT_EQ(error, -ENOENT);

    std::ofstream(path) << "not a secret\n";
    EXPECT_FALSE(hop::security::read_setup_secret(path.c_str(), error));
    EXPECT_EQ(error, -EINVAL);

    std::filesystem::remove(path);
}
