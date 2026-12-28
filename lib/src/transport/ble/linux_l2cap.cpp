#include "hop/transport/ble/linux_l2cap.hpp"
#include "hop/transport/ble/kernel_abi.hpp"
#include <cerrno>
#include <sys/socket.h>

namespace hop::transport::ble {

int read_mtu(int fd, Mtu& mtu) {
    socklen_t length = sizeof(mtu.max_send);
    if (getsockopt(fd, SOL_BLUETOOTH, kernel::BT_SNDMTU, &mtu.max_send, &length) < 0) {
        return -errno;
    }

    length = sizeof(mtu.max_receive);
    if (getsockopt(fd, SOL_BLUETOOTH, kernel::BT_RCVMTU, &mtu.max_receive, &length) < 0) {
        return -errno;
    }

    // A zero MTU means a broken channel. Fail clearly instead of dropping every packet.
    if (mtu.max_send == 0 || mtu.max_receive == 0) {
        return -EPROTO;
    }

    return 0;
}

} // namespace hop::transport::ble
