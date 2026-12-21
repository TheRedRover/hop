#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_CODES_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_CODES_HPP

#include <cstdint>
#include <string_view>

namespace hop::provisioning {

/** Nonterminal stages in Progress messages. The configurator treats unknown ones as ongoing. */
enum class ProgressStage : std::uint64_t {
    Connecting = 1, ///< Joining the network.
};

/** Failure codes carried by Result. Unknown values still indicate failure. */
enum class ResultCode : std::uint64_t {
    Interrupted          = 1, ///< Activation lost.
    AuthenticationFailed = 2, ///< Passphrase rejected.
    NetworkNotFound      = 3, ///< SSID not found.
    NoAddress            = 4, ///< No IP address.
    Timeout              = 5, ///< Took too long.
    ConnectionFailed     = 6, ///< Any other failure.
};

/** Reasons the device rejects a request. */
enum class ErrorCode : std::uint64_t {
    InvalidCredentials      = 1, ///< Bad SSID or passphrase.
    AttemptActive           = 2, ///< Another attempt is running.
    AttemptAlreadyCompleted = 3, ///< Reused a failed attempt ID.
    ConfigurationClosed     = 4, ///< Setup is already done.
    UnknownAttempt          = 5, ///< No such attempt.
};

/** Return a diagnostic name for a progress stage. */
[[nodiscard]]
constexpr std::string_view to_string(ProgressStage stage) noexcept {
    switch (stage) {
        case ProgressStage::Connecting:
            return "Connecting";
    }

    return "Unknown";
}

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
        case ResultCode::ConnectionFailed:
            return "ConnectionFailed";
    }

    return "Unknown";
}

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
        case ErrorCode::UnknownAttempt:
            return "UnknownAttempt";
    }

    return "Unknown";
}

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_CODES_HPP
