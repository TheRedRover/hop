#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGE_CODEC_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGE_CODEC_HPP

#include "hop/provisioning/attempt_id.hpp"
#include "hop/provisioning/error_code.hpp"
#include "hop/provisioning/progress_stage.hpp"
#include "hop/provisioning/result_code.hpp"
#include "hop/wifi/credentials.hpp"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>

namespace hop::provisioning {

/** Fits every request: the largest is a Configure with the longest SSID and WPA3 passphrase. */
inline constexpr std::size_t MAX_REQUEST_SIZE = 256;
/** Fits every reply: the largest is a Result with a 64-bit attempt ID and error code. */
inline constexpr std::size_t MAX_REPLY_SIZE = 64;

/** Request a Wi-Fi connection with the supplied credentials. */
struct Configure {
    AttemptId attempt_id;
    wifi::WifiCredentials credentials;

    /** Return true if both the SSID and the authentication settings are valid. */
    [[nodiscard]]
    bool is_valid() const noexcept {
        return wifi::is_valid_credentials(credentials);
    }

    /** Compare the attempt ID and Wi-Fi credentials. */
    bool operator==(const Configure&) const = default;
};

/** The device accepted the attempt. The Wi-Fi outcome is still pending. */
struct Accepted {
    AttemptId attempt_id;

    /** Compare the accepted attempt IDs. */
    bool operator==(const Accepted&) const = default;
};

/** Report a nonterminal stage. */
struct Progress {
    AttemptId attempt_id;
    ProgressStage stage;

    /** Compare the attempt ID and the reported stage. */
    bool operator==(const Progress&) const = default;
};

/** An absent error code means success. */
struct Result {
    AttemptId attempt_id;
    std::optional<ResultCode> error_code;

    /** Compare the attempt ID and the optional failure code. */
    bool operator==(const Result&) const = default;
};

/** Query the progress or result of an attempt, including after a reconnect. */
struct GetResult {
    AttemptId attempt_id;

    /** Check whether both queries target the same attempt. */
    bool operator==(const GetResult&) const = default;
};

/** Acknowledge a successful result so the device can close setup. */
struct Acknowledge {
    AttemptId attempt_id;

    /** Compare the acknowledged attempt IDs. */
    bool operator==(const Acknowledge&) const = default;
};

/** Report a protocol error. */
struct Error {
    AttemptId attempt_id;
    ErrorCode code;

    /** Compare the attempt ID and protocol error code. */
    bool operator==(const Error&) const = default;
};

/** Only these messages can be sent by a configurator. */
using Request = std::variant<Configure, GetResult, Acknowledge>;

/** Messages the device can send to the configurator. */
using Reply = std::variant<Accepted, Progress, Result, Error>;

/**
 * Decode exactly one request, copying any credentials out of the input buffer.
 * Return std::nullopt for replies, malformed input or trailing bytes.
 */
[[nodiscard]]
std::optional<Request> decode_request(std::span<const std::uint8_t> input);

/** Decode one reply, rejecting requests, malformed input and trailing bytes. */
[[nodiscard]]
std::optional<Reply> decode_reply(std::span<const std::uint8_t> input);

/**
 * Encode a request. A Configure is validated first, so invalid settings never leave the
 * configurator.
 *
 * @param output Destination buffer. Discard its contents on failure.
 * @return The byte count on success, or std::nullopt on failure.
 */
[[nodiscard]]
std::optional<std::size_t> encode(const Request& request, std::span<std::uint8_t> output);

/**
 * Encode a reply.
 *
 * @param output Destination buffer. Discard its contents on failure.
 * @return The byte count on success, or std::nullopt on failure.
 */
[[nodiscard]]
std::optional<std::size_t> encode(const Reply& reply, std::span<std::uint8_t> output);

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGE_CODEC_HPP
