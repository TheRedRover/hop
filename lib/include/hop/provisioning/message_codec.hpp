#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGE_CODEC_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGE_CODEC_HPP

#include "hop/provisioning/messages.hpp"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace hop::provisioning {

/** Fits every request: the largest is a Configure with the longest SSID and WPA3 passphrase. */
inline constexpr std::size_t MAX_REQUEST_SIZE = 256;
/** Fits every reply: the largest is a Result with a 64-bit attempt ID and error code. */
inline constexpr std::size_t MAX_REPLY_SIZE = 64;

/**
 * Decode exactly one request, copying the credentials out of the input buffer.
 *
 * The SSID and passphrase lengths are checked here. The caller still validates the credentials,
 * so the device can answer InvalidCredentials instead of dropping the request.
 *
 * @param input One encoded message. It is only borrowed during the call.
 * @return The request, or std::nullopt for replies, malformed input or trailing bytes.
 */
[[nodiscard]]
std::optional<Request> decode_request(std::span<const std::uint8_t> input);

/** Decode exactly one reply, rejecting requests, malformed input and trailing bytes. */
[[nodiscard]]
std::optional<Reply> decode_reply(std::span<const std::uint8_t> input);

/**
 * Encode a request. Invalid credentials are refused, so they never leave the configurator.
 *
 * @param request The request to encode.
 * @param output Destination buffer. Discard its contents on failure.
 * @return The byte count, or std::nullopt if the request is invalid or does not fit.
 */
[[nodiscard]]
std::optional<std::size_t> encode(const Request& request, std::span<std::uint8_t> output);

/**
 * Encode a reply.
 *
 * @param reply The reply to encode.
 * @param output Destination buffer. Discard its contents on failure.
 * @return The byte count, or std::nullopt if the reply does not fit.
 */
[[nodiscard]]
std::optional<std::size_t> encode(const Reply& reply, std::span<std::uint8_t> output);

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGE_CODEC_HPP
