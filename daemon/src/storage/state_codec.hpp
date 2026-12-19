#ifndef HOP_DAEMON_SRC_STORAGE_STATE_CODEC_HPP
#define HOP_DAEMON_SRC_STORAGE_STATE_CODEC_HPP

#include "provisioning/state.hpp"
#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

namespace hop::daemon::storage::state_codec {

/** Fits the longest record: a 20-digit attempt ID, a profile UUID and the newline. */
using RecordBuffer = std::array<char, 80>;

/**
 * Write one state record, such as "HOP1 starting 42 <uuid>\n".
 *
 * @return The record length, or std::nullopt if the state holds a null profile UUID.
 */
[[nodiscard]]
std::optional<std::size_t> encode(RecordBuffer& buffer, const provisioning::State& state) noexcept;

/** Decode one complete record, including its final newline. */
[[nodiscard]]
std::optional<provisioning::State> decode(std::string_view record) noexcept;

} // namespace hop::daemon::storage::state_codec

#endif // HOP_DAEMON_SRC_STORAGE_STATE_CODEC_HPP
