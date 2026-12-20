#ifndef HOP_LIB_INCLUDE_HOP_WIFI_CREDENTIALS_HPP
#define HOP_LIB_INCLUDE_HOP_WIFI_CREDENTIALS_HPP

#include "hop/detail/validation.hpp"
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace hop::wifi {

inline constexpr std::size_t SSID_MAX_LENGTH = 32;
inline constexpr std::size_t WPA2_PASSPHRASE_MIN_LENGTH = 8;
inline constexpr std::size_t WPA2_PASSPHRASE_MAX_LENGTH = 63;
/** SAE itself has no limit. HOP sets one so that every Configure fits MAX_REQUEST_SIZE. */
inline constexpr std::size_t WPA3_PASSPHRASE_MAX_LENGTH = 128;

/** Select compatible mode or require WPA3. */
enum class PersonalSecurity { Wpa2Wpa3, Wpa3Only };

/** Personal Wi-Fi authentication settings. */
struct PersonalAuth {
    /** Require the caller to choose a security mode. */
    PersonalAuth(std::string password, PersonalSecurity mode)
        : passphrase(std::move(password)), security(mode) {}

    std::string passphrase;
    PersonalSecurity security;

    bool operator==(const PersonalAuth&) const = default;
};

/** Supported Wi-Fi authentication methods. */
using WifiAuth = std::variant<PersonalAuth>;

/** Network name and authentication settings. */
struct WifiCredentials {
    std::string ssid;
    WifiAuth auth;

    bool operator==(const WifiCredentials&) const = default;
};

/** Accept SSIDs of 1 to 32 bytes. */
[[nodiscard]]
constexpr bool is_valid_ssid(std::string_view ssid) noexcept {
    return !ssid.empty() && ssid.size() <= SSID_MAX_LENGTH;
}

/** Validate a WPA2-compatible passphrase. */
[[nodiscard]]
constexpr bool is_valid_wpa2_passphrase(std::string_view passphrase) noexcept {
    return passphrase.size() >= WPA2_PASSPHRASE_MIN_LENGTH &&
           passphrase.size() <= WPA2_PASSPHRASE_MAX_LENGTH &&
           detail::is_printable_ascii(passphrase);
}

/** Apply HOP's printable ASCII policy for WPA3-only networks. */
[[nodiscard]]
constexpr bool is_valid_wpa3_passphrase(std::string_view passphrase) noexcept {
    return !passphrase.empty() && passphrase.size() <= WPA3_PASSPHRASE_MAX_LENGTH &&
           detail::is_printable_ascii(passphrase);
}

/** Select the passphrase rules for the requested security mode. */
[[nodiscard]]
inline bool is_valid_personal_auth(const PersonalAuth& auth) noexcept {
    switch (auth.security) {
        case PersonalSecurity::Wpa2Wpa3:
            return is_valid_wpa2_passphrase(auth.passphrase);
        case PersonalSecurity::Wpa3Only:
            return is_valid_wpa3_passphrase(auth.passphrase);
    }

    return false;
}

/** Validate the network name and authentication settings. */
[[nodiscard]]
inline bool is_valid_credentials(const WifiCredentials& credentials) noexcept {
    const auto* auth = std::get_if<PersonalAuth>(&credentials.auth);
    return is_valid_ssid(credentials.ssid) && auth && is_valid_personal_auth(*auth);
}

} // namespace hop::wifi

#endif // HOP_LIB_INCLUDE_HOP_WIFI_CREDENTIALS_HPP
