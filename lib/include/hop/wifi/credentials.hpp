#ifndef HOP_LIB_INCLUDE_HOP_WIFI_CREDENTIALS_HPP
#define HOP_LIB_INCLUDE_HOP_WIFI_CREDENTIALS_HPP

#include "hop/detail/validation.hpp"
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

namespace hop::wifi {

inline constexpr std::size_t SSID_MAX_LENGTH = 32;
inline constexpr std::size_t WPA2_PASSPHRASE_MIN_LENGTH = 8;
inline constexpr std::size_t WPA2_PASSPHRASE_MAX_LENGTH = 63;
/** SAE itself has no limit. HOP sets one so that every Configure fits MAX_REQUEST_SIZE. */
inline constexpr std::size_t WPA3_PASSPHRASE_MAX_LENGTH = 128;

/**
 * A Wi-Fi passphrase that overwrites its bytes when it is destroyed.
 *
 * The text is kept inside the object, never on the heap, so a copy or a move cannot leave it in
 * freed memory: every copy wipes itself. Longer text is cut one byte past the longest valid
 * passphrase, which still fails validation.
 */
class Passphrase {
  public:
    /** The most bytes kept: one more than the longest valid passphrase. */
    static constexpr std::size_t CAPACITY = WPA3_PASSPHRASE_MAX_LENGTH + 1;

    /**
     * Read one line from a borrowed descriptor and retry interrupted reads.
     * @param error Receives zero or a negative errno. No partial result on failure.
     */
    [[nodiscard]]
    static std::optional<Passphrase> read_line(int fd, int& error);

    Passphrase() noexcept = default;
    explicit Passphrase(std::string_view text) noexcept;
    ~Passphrase();

    Passphrase(const Passphrase&) noexcept = default;
    Passphrase& operator=(const Passphrase&) noexcept = default;

    [[nodiscard]]
    std::string_view view() const noexcept {
        return {m_bytes.data(), m_size};
    }

    /** The text followed by a zero byte, for C APIs. */
    [[nodiscard]]
    const char* c_str() const noexcept {
        return m_bytes.data();
    }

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

    bool operator==(const PersonalAuth&) const = default;
};

/** Reserve the authentication variant for future methods such as Enterprise. */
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
            return is_valid_wpa2_passphrase(auth.passphrase.view());
        case PersonalSecurity::Wpa3Only:
            return is_valid_wpa3_passphrase(auth.passphrase.view());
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
