#ifndef HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_LINUX_L2CAP_HPP
#define HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_LINUX_L2CAP_HPP

#include "hop/transport/ble/l2cap.hpp"

namespace hop::transport::ble {

/**
 * Read both MTUs of a connected L2CAP socket.
 *
 * @param fd The connected socket.
 * @param mtu Receives both MTUs.
 * @return 0, a negative errno, or -EPROTO if the kernel reports a zero MTU.
 */
[[nodiscard]]
int read_mtu(int fd, Mtu& mtu);

} // namespace hop::transport::ble

#endif // HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_LINUX_L2CAP_HPP
