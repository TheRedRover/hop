#ifndef HOP_LIB_INCLUDE_HOP_WIFI_CREDENTIALS_HPP
#define HOP_LIB_INCLUDE_HOP_WIFI_CREDENTIALS_HPP

#include "hop/detail/validation.hpp"
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace hop::wifi {

// All lengths count bytes, so a UTF-8 character can take up to four of them.
inline constexpr std::size_t SSID_MAX_LENGTH            = 32;
inline constexpr std::size_t WPA2_PASSPHRASE_MIN_LENGTH = 8;
inline constexpr std::size_t WPA2_PASSPHRASE_MAX_LENGTH = 63;
/** WPA3 allows longer passphrases. HOP stops at 128 so every request fits one packet. */
inline constexpr std::size_t WPA3_PASSPHRASE_MAX_LENGTH = 128;

/**
 * A Wi-Fi passphrase kept inline and wiped on destruction.
 *
 * Each copy owns its own buffer, so copies never share memory that one of them frees unwiped.
 * Oversized text keeps one extra byte, so validation still sees that it is too long.
 */
class Passphrase {
  public:
    /** The most bytes kept: one more than the longest valid passphrase. */
    static constexpr std::size_t CAPACITY = WPA3_PASSPHRASE_MAX_LENGTH + 1;

    /**
     * Read through the first newline or the end of input, retrying interrupted reads.
     *
     * @param fd Borrowed descriptor. An oversized line may leave unread bytes.
     * @param error Zero on success, -EMSGSIZE for an oversized line or a negative read error.
     * @return The line without its newline, or std::nullopt if error is set.
     */
    [[nodiscard]]
    static std::optional<Passphrase> read_line(int fd, int& error);

    /** Create an empty passphrase. */
    Passphrase() noexcept = default;

    /** Keep at most CAPACITY bytes of the text. */
    explicit Passphrase(std::string_view text) noexcept;

    /** Wipe the whole buffer, including unused bytes. */
    ~Passphrase();

    Passphrase(const Passphrase&) noexcept            = default;
    Passphrase& operator=(const Passphrase&) noexcept = default;

    /** Borrow the text without the terminating zero. */
    [[nodiscard]]
    std::string_view view() const noexcept {
        return {m_bytes.data(), m_size};
    }

    /** Borrow the text followed by a zero byte, for C APIs. */
    [[nodiscard]]
    const char* c_str() const noexcept {
        return m_bytes.data();
    }

    /** Compare the stored bytes, including embedded zeros. */
    bool operator==(const Passphrase& other) const noexcept {
        return view() == other.view();
    }

  private:
    // One byte more than CAPACITY keeps the text zero-terminated.
    std::array<char, CAPACITY + 1> m_bytes{};
    std::size_t m_size = 0;
};

/** The security modes a personal (pre-shared key) network can require. */
enum class PersonalSecurity {
    Wpa2Wpa3, ///< WPA2/WPA3 mixed mode.
    Wpa3Only, ///< WPA3 only.
};

/** The network to join and how to authenticate to it. */
struct WifiCredentials {
    /** Require every field, so the security mode is always an explicit choice. */
    WifiCredentials(std::string network, std::string_view password, PersonalSecurity mode)
        : ssid(std::move(network)), passphrase(password), security(mode) {}

    std::string ssid;
    Passphrase passphrase;
    PersonalSecurity security;

    bool operator==(const WifiCredentials&) const = default;
};

/** Return true for SSIDs of 1 to 32 bytes. SSIDs are bytes, so any value is allowed. */
[[nodiscard]]
constexpr bool is_valid_ssid(std::string_view ssid) noexcept {
    return !ssid.empty() && ssid.size() <= SSID_MAX_LENGTH;
}

/**
 * Return true for 8 to 63 bytes of printable UTF-8.
 *
 * 802.11 asks for ASCII here, but wpa_supplicant and NetworkManager pass any UTF-8 through, and
 * access points configured with such a passphrase exist.
 */
[[nodiscard]]
constexpr bool is_valid_wpa2_passphrase(std::string_view passphrase) noexcept {
    return passphrase.size() >= WPA2_PASSPHRASE_MIN_LENGTH &&
           passphrase.size() <= WPA2_PASSPHRASE_MAX_LENGTH && detail::is_printable_utf8(passphrase);
}

/** Return true for 1 to 128 bytes of printable UTF-8. */
[[nodiscard]]
constexpr bool is_valid_wpa3_passphrase(std::string_view passphrase) noexcept {
    return !passphrase.empty() && passphrase.size() <= WPA3_PASSPHRASE_MAX_LENGTH &&
           detail::is_printable_utf8(passphrase);
}

/** Return true if the SSID is valid and the passphrase suits the security mode. */
[[nodiscard]]
inline bool is_valid_credentials(const WifiCredentials& credentials) noexcept {
    if (!is_valid_ssid(credentials.ssid)) {
        return false;
    }

    // A network that still accepts WPA2 clients needs a passphrase that WPA2 accepts.
    switch (credentials.security) {
        case PersonalSecurity::Wpa2Wpa3:
            return is_valid_wpa2_passphrase(credentials.passphrase.view());
        case PersonalSecurity::Wpa3Only:
            return is_valid_wpa3_passphrase(credentials.passphrase.view());
    }

    return false;
}

} // namespace hop::wifi

#endif // HOP_LIB_INCLUDE_HOP_WIFI_CREDENTIALS_HPP
