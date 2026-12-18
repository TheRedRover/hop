#include <hop/device_id.hpp>
#include <gtest/gtest.h>
#include <optional>

static_assert(hop::is_valid_device_id("A7F3B291"));
static_assert(!hop::is_valid_device_id("a7F3B291"));

/** Preserve the full device ID in the BLE local name. */
TEST(BleLocalName, PrefixesDeviceId) {
    EXPECT_EQ(hop::make_ble_local_name("A7F3B291"), "HOP-A7F3B291");
}

/** Reject an invalid ID instead of advertising it. */
TEST(BleLocalName, RejectsInvalidDeviceId) {
    EXPECT_EQ(hop::make_ble_local_name("A7F3B29G"), std::nullopt);
}

/** Accept eight hexadecimal digits with uppercase letters. */
TEST(DeviceId, AcceptsValidIds) {
    EXPECT_TRUE(hop::is_valid_device_id("A7F3B291"));
    EXPECT_TRUE(hop::is_valid_device_id("01234567"));
    EXPECT_TRUE(hop::is_valid_device_id("89ABCDEF"));
}

/** Require exactly eight characters. */
TEST(DeviceId, RejectsWrongLength) {
    EXPECT_FALSE(hop::is_valid_device_id(""));
    EXPECT_FALSE(hop::is_valid_device_id("A7F3B29"));
    EXPECT_FALSE(hop::is_valid_device_id("A7F3B2910"));
}

/** Reject lowercase letters, non-hex digits and whitespace. */
TEST(DeviceId, RejectsInvalidCharacters) {
    EXPECT_FALSE(hop::is_valid_device_id("a7F3B291"));
    EXPECT_FALSE(hop::is_valid_device_id("A7F3B29G"));
    EXPECT_FALSE(hop::is_valid_device_id("A7F B291"));
}
