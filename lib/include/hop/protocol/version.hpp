#ifndef HOP_LIB_INCLUDE_HOP_PROTOCOL_VERSION_HPP
#define HOP_LIB_INCLUDE_HOP_PROTOCOL_VERSION_HPP

#include <cstdint>

namespace hop::protocol {

inline constexpr std::uint8_t PROTOCOL_VERSION = 1;

/** Check whether the peer's protocol version is supported. */
[[nodiscard]]
constexpr bool is_supported_version(std::uint8_t version) noexcept {
    return version == PROTOCOL_VERSION;
}

} // namespace hop::protocol

#endif // HOP_LIB_INCLUDE_HOP_PROTOCOL_VERSION_HPP
