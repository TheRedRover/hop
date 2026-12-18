#ifndef HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_LOCAL_NAME_HPP
#define HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_LOCAL_NAME_HPP

#include "hop/device/device_id.hpp"
#include <optional>
#include <string>
#include <string_view>

namespace hop::transport::ble {

inline constexpr std::string_view LOCAL_NAME_PREFIX = "HOP-";

/** Build the BLE local name or return nullopt for an invalid device ID. */
[[nodiscard]]
inline std::optional<std::string> make_local_name(std::string_view id) {
    if (!device::is_valid_id(id)) {
        return std::nullopt;
    }

    std::string name(LOCAL_NAME_PREFIX);
    name.append(id);
    return name;
}

} // namespace hop::transport::ble

#endif // HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_LOCAL_NAME_HPP
