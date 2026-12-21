#ifndef HOP_LIB_INCLUDE_HOP_WIFI_CREDENTIALS_HPP
#define HOP_LIB_INCLUDE_HOP_WIFI_CREDENTIALS_HPP

#include "hop/detail/validation.hpp"
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace hop::wifi {

inline constexpr std::size_t SSID_MAX_LENGTH = 32;
inline constexpr std::size_t WPA2_PASSPHRASE_MIN_LENGTH = 8;
inline constexpr std::size_t WPA2_PASSPHRASE_MAX_LENGTH = 63;
/** HOP limits the passphrase so every Configure fits MAX_REQUEST_SIZE. */
inline constexpr std::size_t WPA3_PASSPHRASE_MAX_LENGTH = 128;

/**
 * Each copy stores its own passphrase inline and wipes the buffer on destruction.
 * Oversized text retains one extra byte so validation can still detect it.
 */
class Passphrase {
  public:
    /** The most bytes kept: one more than the longest valid passphrase. */
    static constexpr std::size_t CAPACITY = WPA3_PASSPHRASE_MAX_LENGTH + 1;

    /**
     * Read through the first newline or EOF, retrying interrupted reads.
     * @param fd Borrowed descriptor. An oversized line may leave unread bytes.
     * @param error Zero on success, -EMSGSIZE for oversized input or a negative read error.
     */
    [[nodiscard]]
    static std::optional<Passphrase> read_line(int fd, int& error);

    /** Create an empty passphrase with zeroed storage. */
    Passphrase() noexcept = default;

    /** Keep up to CAPACITY bytes so oversized input still fails validation. */
    explicit Passphrase(std::string_view text) noexcept;

    /** Wipe the entire buffer, including any unused bytes. */
    ~Passphrase();

    /** Make an independent copy that wipes its own storage on destruction. */
    Passphrase(const Passphrase&) noexcept = default;

    /** Replace the entire buffer, including bytes beyond the new length. */
    Passphrase& operator=(const Passphrase&) noexcept = default;

    /** Borrow the stored bytes without the trailing terminator. */
    [[nodiscard]]
    std::string_view view() const noexcept {
        return {m_bytes.data(), m_size};
    }

    /** The text followed by a zero byte, for C APIs. */
    [[nodiscard]]
    const char* c_str() const noexcept {
        return m_bytes.data();
    }

    /** Compare the stored lengths and bytes, including embedded zeros. */
    bool operator==(const Passphrase& other) const noexcept {
        return view() == other.view();
    }

  private:
    /** One extra byte keeps the text zero-terminated. */
    std::array<char, CAPACITY + 1> m_bytes{};
    std::size_t m_size = 0;
};

/** Select compatible mode or require WPA3. */
enum class PersonalSecurity { Wpa2Wpa3, Wpa3Only };

/** Personal Wi-Fi authentication settings. */
struct PersonalAuth {
    /** Require the caller to choose a security mode. */
    PersonalAuth(std::string_view password, PersonalSecurity mode)
        : passphrase(password), security(mode) {}

    Passphrase passphrase;
    PersonalSecurity security;

    /** Compare the passphrase and the required security mode. */
    bool operator==(const PersonalAuth&) const = default;
};

/** Network name and authentication settings. */
struct WifiCredentials {
    std::string ssid;
    PersonalAuth auth;

    /** Compare the SSID bytes and authentication settings. */
    bool operator==(const WifiCredentials&) const = default;
};

/** Return true for SSIDs containing 1 to 32 bytes, including embedded zeros. */
[[nodiscard]]
constexpr bool is_valid_ssid(std::string_view ssid) noexcept {
    return !ssid.empty() && ssid.size() <= SSID_MAX_LENGTH;
}

/** Return true for 8 to 63 printable ASCII bytes. */
[[nodiscard]]
constexpr bool is_valid_wpa2_passphrase(std::string_view passphrase) noexcept {
    return passphrase.size() >= WPA2_PASSPHRASE_MIN_LENGTH &&
           passphrase.size() <= WPA2_PASSPHRASE_MAX_LENGTH &&
           detail::is_printable_ascii(passphrase);
}

/** Return true for 1 to 128 printable ASCII bytes in WPA3-only mode. */
[[nodiscard]]
constexpr bool is_valid_wpa3_passphrase(std::string_view passphrase) noexcept {
    return !passphrase.empty() && passphrase.size() <= WPA3_PASSPHRASE_MAX_LENGTH &&
           detail::is_printable_ascii(passphrase);
}

/** Return true if the passphrase satisfies the selected security mode. */
[[nodiscard]]
inline bool is_valid_personal_auth(const PersonalAuth& auth) noexcept {
    switch (auth.security) {
        case PersonalSecurity::Wpa2Wpa3:
            return is_valid_wpa2_passphrase(auth.passphrase.view());
        case PersonalSecurity::Wpa3Only:
            return is_valid_wpa3_passphrase(auth.passphrase.view());
    }

    return false;
}

/** Return true if both the SSID and the authentication settings are valid. */
[[nodiscard]]
inline bool is_valid_credentials(const WifiCredentials& credentials) noexcept {
    return is_valid_ssid(credentials.ssid) && is_valid_personal_auth(credentials.auth);
}

} // namespace hop::wifi

#endif // HOP_LIB_INCLUDE_HOP_WIFI_CREDENTIALS_HPP
