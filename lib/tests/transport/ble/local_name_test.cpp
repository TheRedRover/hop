#include "hop/transport/ble/local_name.hpp"
#include <gtest/gtest.h>

namespace {

/** The name carries the whole device ID, so a configurator can find one device among many. */
TEST(BleLocalName, PrefixesTheDeviceId) {
    EXPECT_EQ(hop::transport::ble::make_local_name("A7F3B291"), "HOP-A7F3B291");
}

} // namespace
