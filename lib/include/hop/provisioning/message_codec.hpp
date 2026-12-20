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

/** Apply the supplied Wi-Fi settings. */
struct Configure {
    AttemptId attempt_id;
    wifi::WifiCredentials credentials;

    /** Check whether the supplied network settings are valid. */
    [[nodiscard]]
    bool is_valid() const noexcept {
        return wifi::is_valid_credentials(credentials);
    }

    bool operator==(const Configure&) const = default;
};

/** Confirm receipt of a configuration. */
struct Accepted {
    AttemptId attempt_id;

    bool operator==(const Accepted&) const = default;
};

/** Report a nonterminal stage. */
struct Progress {
    AttemptId attempt_id;
    ProgressStage stage;

    bool operator==(const Progress&) const = default;
};

/** An absent error code means success. */
struct Result {
    AttemptId attempt_id;
    std::optional<ResultCode> error_code;

    bool operator==(const Result&) const = default;
};

/** Retrieve the outcome after reconnecting. */
struct GetResult {
    AttemptId attempt_id;

    bool operator==(const GetResult&) const = default;
};

/** Confirm receipt of the final result. */
struct Acknowledge {
    AttemptId attempt_id;

    bool operator==(const Acknowledge&) const = default;
};

/** Report a protocol error. */
struct Error {
    AttemptId attempt_id;
    ErrorCode code;

    bool operator==(const Error&) const = default;
};

/** Only these messages can be sent by a configurator. */
using Request = std::variant<Configure, GetResult, Acknowledge>;

/** Only replies can be queued for a configurator. */
using Reply = std::variant<Accepted, Progress, Result, Error>;

/** An owning message independent of the input buffer. */
using Message = std::variant<Configure, Accepted, Progress, Result, GetResult, Acknowledge, Error>;

/** Check whether the configurator sends this message to the device. */
[[nodiscard]]
bool is_request(const Message& message) noexcept;

/** Check whether the device sends this message to the configurator. */
[[nodiscard]]
bool is_reply(const Message& message) noexcept;

/**
 * Decode exactly one provisioning message that matches the wire schema.
 *
 * @param input CBOR bytes for a single provisioning message.
 * @return An owning message, or std::nullopt for invalid input or trailing bytes.
 */
[[nodiscard]]
std::optional<Message> decode(std::span<const std::uint8_t> input);

/**
 * Encode any message with the matching overload below.
 *
 * @param output Destination buffer. Discard its contents on failure.
 * @return The byte count on success, or std::nullopt on failure.
 */
[[nodiscard]]
std::optional<std::size_t> encode(const Message& message, std::span<std::uint8_t> output);

/**
 * Encode a configuration request after validating its network settings.
 *
 * @param request Attempt ID and credentials to encode.
 * @param output Destination buffer. Discard its contents on failure.
 * @return The byte count on success, or std::nullopt on failure.
 */
[[nodiscard]]
std::optional<std::size_t> encode(const Configure& request, std::span<std::uint8_t> output);

/**
 * Encode an Accepted message into the caller's buffer.
 *
 * @param confirmation Confirmation carrying the attempt ID.
 * @param output Destination buffer. Discard its contents on failure.
 * @return The byte count on success, or std::nullopt on failure.
 */
[[nodiscard]]
std::optional<std::size_t> encode(Accepted confirmation, std::span<std::uint8_t> output);

/**
 * Encode a Progress message.
 *
 * @param update Current stage of the attempt.
 * @param output Destination buffer. Discard its contents on failure.
 * @return The byte count on success, or std::nullopt on failure.
 */
[[nodiscard]]
std::optional<std::size_t> encode(Progress update, std::span<std::uint8_t> output);

/**
 * Encode the final outcome of an attempt.
 *
 * @param outcome Attempt ID and optional failure code.
 * @param output Destination buffer. Discard its contents on failure.
 * @return The byte count on success, or std::nullopt on failure.
 */
[[nodiscard]]
std::optional<std::size_t> encode(Result outcome, std::span<std::uint8_t> output);

/**
 * Encode an Error message.
 *
 * @param failure Protocol error for the attempt.
 * @param output Destination buffer. Discard its contents on failure.
 * @return The byte count on success, or std::nullopt on failure.
 */
[[nodiscard]]
std::optional<std::size_t> encode(Error failure, std::span<std::uint8_t> output);

/**
 * Encode a GetResult message.
 *
 * @param query Result query for an earlier attempt.
 * @param output Destination buffer. Discard its contents on failure.
 * @return The byte count on success, or std::nullopt on failure.
 */
[[nodiscard]]
std::optional<std::size_t> encode(GetResult query, std::span<std::uint8_t> output);

/**
 * Encode an Acknowledge message.
 *
 * @param ack Confirmation of result delivery.
 * @param output Destination buffer. Discard its contents on failure.
 * @return The byte count on success, or std::nullopt on failure.
 */
[[nodiscard]]
std::optional<std::size_t> encode(Acknowledge ack, std::span<std::uint8_t> output);

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGE_CODEC_HPP
