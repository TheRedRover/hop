#ifndef HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_LOCAL_NAME_HPP
#define HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_LOCAL_NAME_HPP

#include <optional>
#include <string>
#include <string_view>

namespace hop::transport::ble {

inline constexpr std::string_view LOCAL_NAME_PREFIX = "HOP-";

/** Build the BLE local name or return nullopt for an invalid device ID. */
[[nodiscard]]
std::optional<std::string> make_local_name(std::string_view id);

} // namespace hop::transport::ble

#endif // HOP_LIB_INCLUDE_HOP_TRANSPORT_BLE_LOCAL_NAME_HPP
