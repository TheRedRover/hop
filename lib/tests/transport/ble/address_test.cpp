#include "hop/transport/ble/address.hpp"
#include <gtest/gtest.h>

using hop::transport::ble::Address;
using hop::transport::ble::format_address;
using hop::transport::ble::parse_address;

namespace {

/** Keep the bytes in the order they are written, in either letter case. */
TEST(BleAddress, ParsesMostSignificantByteFirst) {
    const Address expected{{0xB8, 0x27, 0xEB, 0xD6, 0x41, 0x8F}};
    EXPECT_EQ(parse_address("B8:27:EB:D6:41:8F"), expected);
    EXPECT_EQ(parse_address("b8:27:eb:d6:41:8f"), expected);
}

/** Write upper-case hex with leading zeros, so the output parses back to the same address. */
TEST(BleAddress, FormatsWhatItParses) {
    const Address address{{0xB8, 0x27, 0xEB, 0xD6, 0x41, 0x0F}};
    EXPECT_EQ(format_address(address), "B8:27:EB:D6:41:0F");
    EXPECT_EQ(parse_address(format_address(address)), address);
}

/** Reject anything that is not six colon-separated hex bytes. */
TEST(BleAddress, RejectsMalformedText) {
    for (const auto* text : {"", "B8:27:EB:D6:41", "B8:27:EB:D6:41:8G", "B8-27-EB-D6-41-8F",
                             "B8:27:EB:D6:41:8F:00", "B8:27:EB:D6:41:+F", "B8:27:EB:D6:418F:"}) {
        EXPECT_FALSE(parse_address(text).has_value()) << text;
    }
}

} // namespace
