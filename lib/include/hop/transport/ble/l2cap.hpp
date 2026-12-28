#ifndef HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_L2CAP_HPP
#define HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_L2CAP_HPP

#include <cstdint>

namespace hop::transport::ble {

/** The fixed LE L2CAP PSM of HOP, so the configurator can connect without GATT discovery. */
inline constexpr std::uint16_t L2CAP_PSM = 0x0080;

/** The largest packets a connected L2CAP channel can send and receive. */
struct Mtu {
    std::uint16_t max_send    = 0; ///< Largest packet the peer accepts.
    std::uint16_t max_receive = 0; ///< Largest packet a read returns.
};

} // namespace hop::transport::ble

#endif // HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_L2CAP_HPP
