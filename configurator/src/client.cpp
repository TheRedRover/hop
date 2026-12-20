#include "hop/configurator/client.hpp"
#include "hop/security/secret.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <span>
#include <utility>

namespace hop::configurator {

Client::Client(std::unique_ptr<Transport> transport) : m_transport(std::move(transport)) {}

int Client::send(const provisioning::Message& request) {
    if (!provisioning::is_request(request)) {
        return -EINVAL;
    }

    std::array<std::uint8_t, provisioning::MAX_REQUEST_SIZE> packet{};
    const auto size = provisioning::encode(request, packet);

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
    std::array<std::uint8_t, provisioning::MAX_REPLY_SIZE> packet{};
    const int length = m_transport->receive_packet(packet, timeout);
    if (length < 0) {
        error = length;
        return std::nullopt;
    }

    auto message = provisioning::decode(std::span(packet.data(), static_cast<std::size_t>(length)));
    if (!message || !provisioning::is_reply(*message)) {
        error = -EBADMSG;
        return std::nullopt;
    }

    error = 0;
    return message;
}

} // namespace hop::configurator
