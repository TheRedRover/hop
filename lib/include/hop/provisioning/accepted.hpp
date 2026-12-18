#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_ACCEPTED_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_ACCEPTED_HPP

#include <hop/provisioning/attempt_id.hpp>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace hop::provisioning {

/** Return the encoded size or nullopt on failure. Discard partial output on error. */
[[nodiscard]] std::optional<std::size_t> encode_accepted(AttemptId id,
                                                         std::span<std::uint8_t> output) noexcept;

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_ACCEPTED_HPP
