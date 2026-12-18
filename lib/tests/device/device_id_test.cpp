#include <hop/device/device_id.hpp>
#include <gtest/gtest.h>

static_assert(hop::device::is_valid_id("A7F3B291"));
static_assert(!hop::device::is_valid_id("a7F3B291"));

/** Accept eight hexadecimal digits with uppercase letters. */
TEST(DeviceId, AcceptsValidIds) {
    EXPECT_TRUE(hop::device::is_valid_id("A7F3B291"));
    EXPECT_TRUE(hop::device::is_valid_id("01234567"));
    EXPECT_TRUE(hop::device::is_valid_id("89ABCDEF"));
}

/** Require exactly eight characters. */
TEST(DeviceId, RejectsWrongLength) {
    EXPECT_FALSE(hop::device::is_valid_id(""));
    EXPECT_FALSE(hop::device::is_valid_id("A7F3B29"));
    EXPECT_FALSE(hop::device::is_valid_id("A7F3B2910"));
}

/** Reject lowercase letters, non-hex digits and whitespace. */
TEST(DeviceId, RejectsInvalidCharacters) {
    EXPECT_FALSE(hop::device::is_valid_id("a7F3B291"));
    EXPECT_FALSE(hop::device::is_valid_id("A7F3B29G"));
    EXPECT_FALSE(hop::device::is_valid_id("A7F B291"));
}
