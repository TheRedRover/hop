#ifndef HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_L2CAP_HPP
#define HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_L2CAP_HPP

#include <cstdint>

namespace hop::transport::ble {

/**
 * Both peers use this fixed LE L2CAP PSM so the configurator can connect without GATT discovery.
 */
inline constexpr std::uint16_t L2CAP_PSM = 0x0080;

} // namespace hop::transport::ble

#endif // HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_L2CAP_HPP
