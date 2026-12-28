#include "hop/transport/ble/linux_l2cap.hpp"
#include <array>
#include <cerrno>
#include <gtest/gtest.h>
#include <unistd.h>

namespace {

/** Report the failed system call instead of returning made-up MTUs. */
TEST(L2cap, ReportsAnErrorForAnotherKindOfFile) {
    std::array<int, 2> fds{};
    ASSERT_EQ(pipe(fds.data()), 0);

    hop::transport::ble::Mtu mtu;
    EXPECT_EQ(hop::transport::ble::read_mtu(fds[0], mtu), -ENOTSOCK);

    close(fds[0]);
    close(fds[1]);
}

} // namespace
