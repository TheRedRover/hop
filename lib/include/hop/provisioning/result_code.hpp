#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_RESULT_CODE_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_RESULT_CODE_HPP

#include <cstdint>
#include <string_view>

namespace hop::provisioning {

/** Failure codes in Result messages. The configurator shows unknown ones as a generic failure. */
enum class ResultCode : std::uint64_t {
    /** The device restarted before the Wi-Fi connection finished. */
    Interrupted = 1,
    /** The access point rejected the passphrase. */
    AuthenticationFailed = 2,
    /** No access point with the requested SSID was found. */
    NetworkNotFound = 3,
    /** The device associated but did not obtain a usable IP address. */
    NoAddress = 4,
    /** The attempt did not finish within the device's time limit. */
    Timeout = 5,
    /** Association failed and NetworkManager gave no more specific reason. */
    AssociationFailed = 6,
};

/** Return a diagnostic name for a result code. */
[[nodiscard]]
constexpr std::string_view to_string(ResultCode code) noexcept {
    switch (code) {
        case ResultCode::Interrupted:
            return "Interrupted";
        case ResultCode::AuthenticationFailed:
            return "AuthenticationFailed";
        case ResultCode::NetworkNotFound:
            return "NetworkNotFound";
        case ResultCode::NoAddress:
            return "NoAddress";
        case ResultCode::Timeout:
            return "Timeout";
        case ResultCode::AssociationFailed:
            return "AssociationFailed";
    }

    return "Unknown";
}

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_RESULT_CODE_HPP
