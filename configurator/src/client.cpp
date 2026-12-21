#include "hop/configurator/client.hpp"
#include "hop/security/secret.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <span>
#include <utility>
#include <variant>

namespace hop::configurator {

Client::Client(std::unique_ptr<Transport> transport) : m_transport(std::move(transport)) {}

int Client::send(const provisioning::Request& request) {
    std::array<std::uint8_t, provisioning::MAX_REQUEST_SIZE> packet{};

    // Select the encoder for the concrete request type.
    const auto size =
        std::visit([&](const auto& value) { return provisioning::encode(value, packet); }, request);

    int error = -EINVAL;
    if (size) {
        error = m_transport->send_packet(std::span(packet.data(), *size));
    }

    // The packet may hold a Wi-Fi password.
    security::wipe_memory(packet.data(), packet.size());
    return error;
}

std::optional<provisioning::Reply> Client::receive(provisioning::AttemptId expected,
                                                   std::chrono::milliseconds timeout, int& error) {
    std::array<std::uint8_t, provisioning::MAX_REPLY_SIZE> packet{};
    const int length = m_transport->receive_packet(packet, timeout);
    if (length < 0) {
        error = length;
        return std::nullopt;
    }

    auto reply =
        provisioning::decode_reply(std::span(packet.data(), static_cast<std::size_t>(length)));

    // Every reply type carries the ID of the attempt it describes.
    const auto matches = [expected](const auto& value) { return value.attempt_id == expected; };
    if (!reply || !std::visit(matches, *reply)) {
        error = -EBADMSG;
        return std::nullopt;
    }

    error = 0;
    return reply;
}

} // namespace hop::configurator
