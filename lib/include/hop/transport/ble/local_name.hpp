#ifndef HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_LOCAL_NAME_HPP
#define HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_LOCAL_NAME_HPP

#include <string>
#include <string_view>

namespace hop::transport::ble {

/**
 * Starts the name that a device advertises, so a configurator can pick HOP devices out of a
 * scan. The name is only a hint: anyone can advertise it, and the TLS handshake proves the
 * device.
 */
inline constexpr std::string_view LOCAL_NAME_PREFIX = "HOP-";

/** Return the advertised name of a device, such as HOP-A7F3B291. */
[[nodiscard]]
inline std::string make_local_name(std::string_view device_id) {
    std::string name(LOCAL_NAME_PREFIX);
    name.append(device_id);
    return name;
}

} // namespace hop::transport::ble

#endif // HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_LOCAL_NAME_HPP
