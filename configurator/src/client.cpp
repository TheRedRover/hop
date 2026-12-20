#include "hop/configurator/client.hpp"
#include "hop/security/secret.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <span>
#include <type_traits>
#include <utility>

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

    auto message = provisioning::decode(std::span(packet.data(), static_cast<std::size_t>(length)));
    error = -EBADMSG;
    if (!message) {
        return std::nullopt;
    }

    // Only reply types can be returned, and their attempt ID must match the request.
    return std::visit(
        [&](const auto& value) -> std::optional<provisioning::Reply> {
            if constexpr (std::is_constructible_v<provisioning::Reply, decltype(value)>) {
                if (value.attempt_id == expected) {
                    error = 0;
                    return value;
                }
            }

            return std::nullopt;
        },
        *message);
}

} // namespace hop::configurator
