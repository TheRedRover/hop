#ifndef HOP_LIB_INCLUDE_HOP_SECURITY_SETUP_SECRET_HPP
#define HOP_LIB_INCLUDE_HOP_SECURITY_SETUP_SECRET_HPP

#include "hop/detail/validation.hpp"
#include "hop/security/secret.hpp"
#include <cstddef>
#include <optional>
#include <string_view>

namespace hop::security {

/** The setup secret is the TLS pre-shared key that the device and the configurator share. */
inline constexpr std::size_t SETUP_SECRET_LENGTH = 32;
inline constexpr std::size_t SETUP_SECRET_HEX_LENGTH = SETUP_SECRET_LENGTH * 2;
inline constexpr std::string_view SETUP_SECRET_ALPHABET = "0123456789abcdefABCDEF";

/** Return true for exactly 64 hexadecimal digits in either case. */
[[nodiscard]]
constexpr bool is_valid_setup_secret_format(std::string_view secret) noexcept {
    return detail::matches_format(secret, SETUP_SECRET_HEX_LENGTH, SETUP_SECRET_ALPHABET);
}

/** Decode a setup secret from 64 hex digits, or return nullopt for any other text. */
[[nodiscard]]
std::optional<Secret> parse_setup_secret(std::string_view hex);

/**
 * Read a setup secret from the first line of a file.
 *
 * @param path File containing the hex-encoded setup secret.
 * @param error Set to -EINVAL if the line is not a setup secret, or to the negative errno of a
 *              failed read.
 */
[[nodiscard]]
std::optional<Secret> read_setup_secret(const char* path, int& error);

} // namespace hop::security

#endif // HOP_LIB_INCLUDE_HOP_SECURITY_SETUP_SECRET_HPP
