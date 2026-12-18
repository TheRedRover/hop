#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGE_TYPE_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGE_TYPE_HPP

#include <cstdint>
#include <optional>

namespace hop::provisioning {

/** Provisioning messages exchanged after authentication. */
enum class MessageType : std::uint8_t {
    Configure = 0x01,
    Accepted = 0x02,
    Progress = 0x03,
    Result = 0x04,
    GetResult = 0x05,
    Acknowledge = 0x06,
    Error = 0x07
};

/** Decode a wire code or return nullopt for an unknown message. */
[[nodiscard]] constexpr std::optional<MessageType> parse_message_type(std::uint8_t code) noexcept {
    const auto type = static_cast<MessageType>(code);
    switch (type) {
        case MessageType::Configure:
        case MessageType::Accepted:
        case MessageType::Progress:
        case MessageType::Result:
        case MessageType::GetResult:
        case MessageType::Acknowledge:
        case MessageType::Error:
            return type;
    }
    return std::nullopt;
}

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGE_TYPE_HPP
