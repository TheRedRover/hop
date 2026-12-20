#include "hop/configurator/client.hpp"
#include "hop/detail/overloaded.hpp"
#include "hop/security/secret.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <span>
#include <utility>
#include <variant>

namespace hop::configurator {
namespace {

/** Fits a Configure with a 32-byte SSID and a passphrase of about 200 characters. */
constexpr std::size_t REQUEST_CAPACITY = 256;
/** Fits every reply: the largest is a Result with a 64-bit attempt ID and error code. */
constexpr std::size_t REPLY_CAPACITY = 64;

/** Check whether the device may send this message. */
bool is_reply(const provisioning::Message& message) {
    return std::holds_alternative<provisioning::Accepted>(message) ||
           std::holds_alternative<provisioning::Progress>(message) ||
           std::holds_alternative<provisioning::Result>(message) ||
           std::holds_alternative<provisioning::Error>(message);
}

} // namespace

Client::Client(std::unique_ptr<Transport> transport) : m_transport(std::move(transport)) {}

int Client::send(const provisioning::Message& request) {
    std::array<std::uint8_t, REQUEST_CAPACITY> packet{};
    // Only these three types are requests. A reply is never sent to the device.
    const auto encode_request = hop::detail::Overloaded{
        [&packet](const provisioning::Configure& message) {
            return provisioning::encode(message, packet);
        },
        [&packet](const provisioning::GetResult& message) {
            return provisioning::encode(message, packet);
        },
        [&packet](const provisioning::Acknowledge& message) {
            return provisioning::encode(message, packet);
        },
        [](const auto&) -> std::optional<std::size_t> { return std::nullopt; },
    };

    const auto size = std::visit(encode_request, request);

    int error = -EINVAL;
    if (size) {
        error = m_transport->send_packet(std::span(packet.data(), *size));
    }

    // The packet may hold a Wi-Fi password.
    security::wipe_memory(packet.data(), packet.size());
    return error;
}

std::optional<provisioning::Message> Client::receive(std::chrono::milliseconds timeout,
                                                     int& error) {
    std::array<std::uint8_t, REPLY_CAPACITY> packet{};
    const int length = m_transport->receive_packet(packet, timeout);
    if (length < 0) {
        error = length;
        return std::nullopt;
    }

    auto message = provisioning::decode(std::span(packet.data(), static_cast<std::size_t>(length)));
    if (!message || !is_reply(*message)) {
        error = -EBADMSG;
        return std::nullopt;
    }

    error = 0;
    return message;
}

} // namespace hop::configurator
