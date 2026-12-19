#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGE_TYPE_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGE_TYPE_HPP

#include <cstdint>
#include <optional>
#include <string_view>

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
[[nodiscard]]
constexpr std::optional<MessageType> parse_message_type(std::uint8_t code) noexcept {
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

/** Return a diagnostic name for a message type. */
[[nodiscard]]
constexpr std::string_view to_string(MessageType type) noexcept {
    switch (type) {
        case MessageType::Configure:
            return "Configure";
        case MessageType::Accepted:
            return "Accepted";
        case MessageType::Progress:
            return "Progress";
        case MessageType::Result:
            return "Result";
        case MessageType::GetResult:
            return "GetResult";
        case MessageType::Acknowledge:
            return "Acknowledge";
        case MessageType::Error:
            return "Error";
    }

    return "Unknown";
}

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGE_TYPE_HPP
