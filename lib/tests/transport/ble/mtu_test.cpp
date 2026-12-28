#include "hop/transport/ble/kernel_abi.hpp"
#include "hop/transport/ble/linux_l2cap.hpp"
#include <cerrno>
#include <cstdint>
#include <gtest/gtest.h>
#include <sys/socket.h>

namespace {

using hop::transport::ble::Mtu;
using hop::transport::ble::read_mtu;
namespace kernel = hop::transport::ble::kernel;

constexpr int SOCKET_FD = 42;

/** Values returned by the two Bluetooth socket options for one test. */
struct SocketOptions {
    Mtu mtu{64, 512};
    int receive_error = 0;
};

SocketOptions options;

class MtuTest : public testing::Test {
  protected:
    void SetUp() override {
        options = {};
    }
};

} // namespace

/** Emulate the Linux L2CAP socket options in this test executable only. */
extern "C" int __wrap_getsockopt(int fd, int level, int name, void* value, socklen_t* length) {
    EXPECT_EQ(fd, SOCKET_FD);
    EXPECT_EQ(level, SOL_BLUETOOTH);
    if (*length != sizeof(std::uint16_t) ||
        (name != kernel::BT_SNDMTU && name != kernel::BT_RCVMTU)) {
        errno = EINVAL;
        return -1;
    }

    if (name == kernel::BT_RCVMTU && options.receive_error != 0) {
        errno = options.receive_error;
        return -1;
    }

    *static_cast<std::uint16_t*>(value) =
        name == kernel::BT_SNDMTU ? options.mtu.max_send : options.mtu.max_receive;
    return 0;
}

namespace {

/** A peer can accept smaller packets than it sends. */
TEST_F(MtuTest, KeepsTheTwoDirectionsSeparate) {
    Mtu mtu;
    ASSERT_EQ(read_mtu(SOCKET_FD, mtu), 0);
    EXPECT_EQ(mtu.max_send, 64);
    EXPECT_EQ(mtu.max_receive, 512);
}

/** The connection can disappear between the two queries. */
TEST_F(MtuTest, ReportsTheSecondQueryFailure) {
    options.receive_error = ENOTCONN;
    Mtu mtu;
    EXPECT_EQ(read_mtu(SOCKET_FD, mtu), -ENOTCONN);
}

/** Neither direction can carry a packet with a zero MTU. */
TEST_F(MtuTest, RejectsZeroInEitherDirection) {
    Mtu mtu;
    options.mtu = {0, 512};
    EXPECT_EQ(read_mtu(SOCKET_FD, mtu), -EPROTO);
    options.mtu = {64, 0};
    EXPECT_EQ(read_mtu(SOCKET_FD, mtu), -EPROTO);
}

} // namespace
