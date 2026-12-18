#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGE_CODEC_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGE_CODEC_HPP

#include <hop/provisioning/attempt_id.hpp>
#include <hop/wifi/credentials.hpp>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>

namespace hop::provisioning {

/** Apply the supplied Wi-Fi settings. */
struct Configure {
    AttemptId attempt_id;
    wifi::WifiCredentials credentials;

    /** Check whether the supplied network settings are valid. */
    [[nodiscard]] bool is_valid() const noexcept {
        return wifi::is_valid_credentials(credentials);
    }
};

/** Confirm receipt of a configuration. */
struct Accepted {
    AttemptId attempt_id;
};

/** Report a nonterminal stage. */
struct Progress {
    AttemptId attempt_id;
    std::uint64_t stage;
};

/** An absent error code means success. */
struct Result {
    AttemptId attempt_id;
    std::optional<std::uint64_t> error_code;
};

/** Retrieve the outcome after reconnecting. */
struct GetResult {
    AttemptId attempt_id;
};

/** Confirm receipt of the final result. */
struct Acknowledge {
    AttemptId attempt_id;
};

/** Report a protocol error. */
struct Error {
    AttemptId attempt_id;
    std::uint64_t code;
};

/** An owning message independent of the input buffer. */
using Message = std::variant<Configure, Accepted, Progress, Result, GetResult, Acknowledge, Error>;

/**
 * Decode exactly one validated provisioning message.
 *
 * @param input CBOR bytes for a single provisioning message.
 * @return An owning message, or std::nullopt for invalid input or trailing bytes.
 */
[[nodiscard]] std::optional<Message> decode(std::span<const std::uint8_t> input);

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGE_CODEC_HPP
