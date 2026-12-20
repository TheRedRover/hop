#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_ERROR_CODE_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_ERROR_CODE_HPP

#include <cstdint>
#include <string_view>

namespace hop::provisioning {

/** Reasons the device rejects a request. Error messages carry them on the wire. */
enum class ErrorCode : std::uint64_t {
    /** The SSID or authentication settings failed local validation. */
    InvalidCredentials = 1,
    /** An active attempt blocks all Configure requests, including duplicates. */
    AttemptActive = 2,
    /** The request reuses the ID of the last failed attempt. */
    AttemptAlreadyCompleted = 3,
    /** Setup succeeded and this operation is no longer allowed. */
    ConfigurationClosed = 4,
    /** The device could not confirm that its state was saved. */
    StorageWriteFailed = 5,
    /** No active or retained attempt matches the queried ID. */
    UnknownAttempt = 6,
};

/** Return a diagnostic name for an error code. */
[[nodiscard]]
constexpr std::string_view to_string(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::InvalidCredentials:
            return "InvalidCredentials";
        case ErrorCode::AttemptActive:
            return "AttemptActive";
        case ErrorCode::AttemptAlreadyCompleted:
            return "AttemptAlreadyCompleted";
        case ErrorCode::ConfigurationClosed:
            return "ConfigurationClosed";
        case ErrorCode::StorageWriteFailed:
            return "StorageWriteFailed";
        case ErrorCode::UnknownAttempt:
            return "UnknownAttempt";
    }

    return "Unknown";
}

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_ERROR_CODE_HPP
