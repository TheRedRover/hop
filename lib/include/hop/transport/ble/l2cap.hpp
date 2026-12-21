#ifndef HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_L2CAP_HPP
#define HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_L2CAP_HPP

#include <cstdint>

namespace hop::transport::ble {

/**
 * Both peers use this fixed LE L2CAP PSM so the configurator can connect without GATT discovery.
 */
inline constexpr std::uint16_t L2CAP_PSM = 0x0080;

/** The largest packets a connected L2CAP channel can send and receive. */
struct Mtu {
    std::uint16_t send = 0;
    std::uint16_t receive = 0;
};

/**
 * Read both MTUs of a connected L2CAP socket.
 * @return 0, a negative errno, or -EPROTO if the kernel reports a zero MTU.
 */
[[nodiscard]]
int read_mtu(int fd, Mtu& mtu);

} // namespace hop::transport::ble

#endif // HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_L2CAP_HPP
