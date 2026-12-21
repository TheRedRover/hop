#ifndef HOP_LIB_INCLUDE_HOP_DEVICE_DEVICE_ID_HPP
#define HOP_LIB_INCLUDE_HOP_DEVICE_DEVICE_ID_HPP

#include "hop/detail/validation.hpp"
#include <cstddef>
#include <string_view>

namespace hop::device {

inline constexpr std::size_t DEVICE_ID_LENGTH        = 8;
inline constexpr std::string_view DEVICE_ID_ALPHABET = "0123456789ABCDEF";

/** Return true for exactly eight digits from 0–9 and A–F. */
[[nodiscard]]
constexpr bool is_valid_id(std::string_view id) noexcept {
    return detail::matches_format(id, DEVICE_ID_LENGTH, DEVICE_ID_ALPHABET);
}

} // namespace hop::device

#endif // HOP_LIB_INCLUDE_HOP_DEVICE_DEVICE_ID_HPP
