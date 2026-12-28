#include "hop/security/pre_shared_key.hpp"
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <type_traits>

namespace {

using hop::security::PreSharedKey;

constexpr std::string_view COUNTING_HEX =
    "000102030405060708090a0b0c0d0e0f101112131415161718191A1B1C1D1E1F";

// Every key comes from parse or read_file, so none can hold unchecked bytes.
static_assert(!std::is_default_constructible_v<PreSharedKey>);

/** Decode the hex digits into the 32 key bytes, in either case. */
TEST(PreSharedKey, ParsesIntoKeyBytes) {
    const auto key = PreSharedKey::parse(COUNTING_HEX);
    ASSERT_TRUE(key.has_value());

    for (std::size_t index = 0; index < PreSharedKey::LENGTH; ++index) {
        EXPECT_EQ(key->bytes()[index], index) << index;
    }
}

/** Require exactly 64 hex digits. */
TEST(PreSharedKey, ParsesNothingFromOtherText) {
    EXPECT_FALSE(PreSharedKey::parse("").has_value());
    EXPECT_FALSE(PreSharedKey::parse(std::string(63, 'a')).has_value());
    EXPECT_FALSE(PreSharedKey::parse(std::string(65, 'a')).has_value());
    EXPECT_FALSE(PreSharedKey::parse(std::string(63, 'a') + 'G').has_value());
}

/** Read the key from the first line of a file, with or without a line ending. */
TEST(PreSharedKey, ReadsTheFirstLineOfAFile) {
    // Each test has its own file, because ctest may run them at the same time.
    const auto path = std::filesystem::path(testing::TempDir()) / "psk-first-line";
    const std::string hex(COUNTING_HEX);

    for (const std::string& content : {hex, hex + "\n", hex + "\r\n", hex + "\nmore\n"}) {
        std::ofstream(path) << content;
        int error      = 1;
        const auto key = PreSharedKey::read_file(path.c_str(), error);
        ASSERT_TRUE(key.has_value());
        EXPECT_EQ(error, 0);
        EXPECT_EQ(key->bytes()[31], 0x1F);
    }

    std::filesystem::remove(path);
}

/** Tell a missing file from a file that holds no key. */
TEST(PreSharedKey, ReportsWhyAFileHoldsNoKey) {
    const auto path = std::filesystem::path(testing::TempDir()) / "psk-no-key";
    int error       = 0;

    std::filesystem::remove(path);
    EXPECT_FALSE(PreSharedKey::read_file(path.c_str(), error).has_value());
    EXPECT_EQ(error, -ENOENT);

    std::ofstream(path) << "not a key\n";
    EXPECT_FALSE(PreSharedKey::read_file(path.c_str(), error).has_value());
    EXPECT_EQ(error, -EINVAL);

    std::filesystem::remove(path);
}

/** Opening a directory can succeed even though reading key bytes from it fails. */
TEST(PreSharedKey, ReportsAReadErrorAfterOpeningThePath) {
    int error = 0;
    EXPECT_FALSE(PreSharedKey::read_file(testing::TempDir().c_str(), error).has_value());
    EXPECT_EQ(error, -EISDIR);
}

} // namespace
