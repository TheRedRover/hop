#ifndef HOP_LIB_INCLUDE_HOP_SECURITY_SETUP_SECRET_HPP
#define HOP_LIB_INCLUDE_HOP_SECURITY_SETUP_SECRET_HPP

#include "hop/detail/validation.hpp"
#include <cstddef>
#include <string_view>

namespace hop::security {

inline constexpr std::size_t SETUP_SECRET_HEX_LENGTH = 64;
inline constexpr std::string_view SETUP_SECRET_ALPHABET = "0123456789abcdefABCDEF";

/** Check for exactly 64 hexadecimal digits in either case. */
[[nodiscard]] constexpr bool is_valid_setup_secret_format(std::string_view secret) noexcept {
    return detail::matches_format(secret, SETUP_SECRET_HEX_LENGTH, SETUP_SECRET_ALPHABET);
}

} // namespace hop::security

#endif // HOP_LIB_INCLUDE_HOP_SECURITY_SETUP_SECRET_HPP
