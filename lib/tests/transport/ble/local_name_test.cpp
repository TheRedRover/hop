#include "hop/transport/ble/local_name.hpp"
#include <gtest/gtest.h>
#include <optional>

/** Preserve the full device ID in the BLE local name. */
TEST(BleLocalName, PrefixesDeviceId) {
    EXPECT_EQ(hop::transport::ble::make_local_name("A7F3B291"), "HOP-A7F3B291");
}

/** Reject an invalid ID instead of advertising it. */
TEST(BleLocalName, RejectsInvalidDeviceId) {
    EXPECT_EQ(hop::transport::ble::make_local_name("A7F3B29G"), std::nullopt);
}
