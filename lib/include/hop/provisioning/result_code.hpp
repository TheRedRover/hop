#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_RESULT_CODE_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_RESULT_CODE_HPP

#include <cstdint>
#include <string_view>

namespace hop::provisioning {

/** Failure codes carried by Result. Unknown values still indicate failure. */
enum class ResultCode : std::uint64_t {
    /** The expected activation was lost or did not match the device or profile. */
    Interrupted = 1,
    /** Authentication failed or the device kept asking for credentials. */
    AuthenticationFailed = 2,
    /** No access point with the requested SSID was found. */
    NetworkNotFound = 3,
    /** The device could not obtain the required IP configuration. */
    NoAddress = 4,
    /** The attempt did not finish within the device's time limit. */
    Timeout = 5,
    /** The connection attempt or profile save failed without a more specific code. */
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
