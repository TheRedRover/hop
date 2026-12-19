#ifndef HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_L2CAP_HPP
#define HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_L2CAP_HPP

#include <cstdint>

namespace hop::transport::ble {

/**
 * LE L2CAP PSM on which the device accepts configurator connections.
 *
 * The first dynamic LE PSM. It is fixed rather than published over GATT because nothing else
 * on the device listens on L2CAP.
 */
inline constexpr std::uint16_t L2CAP_PSM = 0x0080;

} // namespace hop::transport::ble

#endif // HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_L2CAP_HPP
