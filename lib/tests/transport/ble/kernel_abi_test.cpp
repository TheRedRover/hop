#include "hop/transport/ble/kernel_abi.hpp"
#include <gtest/gtest.h>

using hop::transport::ble::Address;
namespace kernel = hop::transport::ble::kernel;

namespace {

/** The kernel stores the last written byte first. */
TEST(BleKernelAbi, ReversesTheAddressForTheKernel) {
    const Address address{{0xB8, 0x27, 0xEB, 0xD6, 0x41, 0x8F}};
    const kernel::bdaddr_t converted = kernel::to_kernel(address);

    EXPECT_EQ(converted.b[0], 0x8F);
    EXPECT_EQ(converted.b[5], 0xB8);
    EXPECT_EQ(kernel::from_kernel(converted), address);
}

} // namespace
