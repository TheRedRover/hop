#ifndef HOP_LIB_INCLUDE_HOP_DEVICE_ID_HPP
#define HOP_LIB_INCLUDE_HOP_DEVICE_ID_HPP

#include <hop/detail/validation.hpp>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace hop {

inline constexpr std::size_t DEVICE_ID_LENGTH = 8;
inline constexpr std::string_view DEVICE_ID_ALPHABET = "0123456789ABCDEF";
inline constexpr std::string_view BLE_LOCAL_NAME_PREFIX = "HOP-";

/** Check for exactly eight digits from 0–9 and A–F. */
[[nodiscard]] constexpr bool is_valid_device_id(std::string_view id) noexcept {
    return detail::matches_format(id, DEVICE_ID_LENGTH, DEVICE_ID_ALPHABET);
}

/** Build the BLE local name or return nullopt for an invalid device ID. */
[[nodiscard]] inline std::optional<std::string> make_ble_local_name(std::string_view id) {
    if (!is_valid_device_id(id)) {
        return std::nullopt;
    }

    std::string name(BLE_LOCAL_NAME_PREFIX);
    name.append(id);
    return name;
}

} // namespace hop

#endif // HOP_LIB_INCLUDE_HOP_DEVICE_ID_HPP
