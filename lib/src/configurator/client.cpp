#include "hop/configurator/client.hpp"
#include "hop/provisioning/message_codec.hpp"
#include "hop/security/wipe.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <span>
#include <utility>
#include <variant>

namespace hop::configurator {

using hop::provisioning::Reply;
using hop::provisioning::Request;

Client::Client(std::unique_ptr<Transport> transport) : m_transport(std::move(transport)) {}

int Client::send(const Request& request) {
    std::array<std::uint8_t, hop::provisioning::MAX_REQUEST_SIZE> packet{};

    // encode() refuses invalid credentials, so they never leave the laptop.
    const std::optional<std::size_t> size = hop::provisioning::encode(request, packet);

    int error = -EINVAL;
    if (size.has_value()) {
        error = m_transport->send_packet(std::span(packet.data(), *size));
    }

    // The packet may hold a Wi-Fi passphrase.
    hop::security::wipe_memory(packet.data(), packet.size());
    return error;
}

std::optional<Reply> Client::receive(std::chrono::milliseconds timeout, int& error) {
    std::array<std::uint8_t, hop::provisioning::MAX_REPLY_SIZE> packet{};

    const int length = m_transport->receive_packet(packet, timeout);
    if (length < 0) {
        error = length;
        return std::nullopt;
    }

    const auto size            = static_cast<std::size_t>(length);
    std::optional<Reply> reply = hop::provisioning::decode_reply(std::span(packet.data(), size));

    if (!reply.has_value()) {
        error = -EBADMSG;
        return std::nullopt;
    }

    error = 0;
    return reply;
}

} // namespace hop::configurator
