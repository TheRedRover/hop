#include "hop/configurator/tls_transport.hpp"
#include <array>
#include <cerrno>
#include <utility>

namespace hop::configurator {
namespace {

/** Larger than any packet the device sends: it splits its flights to the default MTU of 672. */
constexpr std::size_t PACKET_CAPACITY = 1024;

} // namespace

std::unique_ptr<TlsTransport> TlsTransport::create(std::unique_ptr<Transport> channel,
                                                   const security::DeviceKey& key,
                                                   std::chrono::milliseconds timeout, int& error) {
    std::unique_ptr<TlsTransport> transport(new TlsTransport(std::move(channel)));
    transport->m_session =
        security::TlsSession::create(security::TlsRole::Client, key, *transport->m_channel, error);
    if (!transport->m_session) {
        return nullptr;
    }

    // Wait for each flight of the device until the handshake ends one way or the other.
    const Deadline deadline = std::chrono::steady_clock::now() + timeout;
    int state = transport->m_session->continue_handshake();
    while (state == 0) {
        error = transport->receive_into_session(deadline);
        if (error < 0) {
            return nullptr;
        }

        state = transport->m_session->continue_handshake();
    }

    if (state < 0) {
        error = state;
        return nullptr;
    }

    error = 0;
    return transport;
}

TlsTransport::TlsTransport(std::unique_ptr<Transport> channel) : m_channel(std::move(channel)) {}

int TlsTransport::send_packet(std::span<const std::uint8_t> packet) {
    return m_session->send(packet);
}

int TlsTransport::receive_packet(std::span<std::uint8_t> buffer,
                                 std::chrono::milliseconds timeout) {
    const Deadline deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        // A positive length is a whole record, and a negative value is an error.
        const int length = m_session->read(buffer);
        if (length != 0) {
            return length;
        }

        const int error = receive_into_session(deadline);
        if (error < 0) {
            return error;
        }
    }
}

int TlsTransport::receive_into_session(Deadline deadline) {
    const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
        deadline - std::chrono::steady_clock::now());
    if (remaining.count() <= 0) {
        return -ETIMEDOUT;
    }

    std::array<std::uint8_t, PACKET_CAPACITY> packet{};
    const int length = m_channel->receive_packet(packet, remaining);
    if (length < 0) {
        return length;
    }

    m_session->receive(std::span(packet.data(), static_cast<std::size_t>(length)));
    return 0;
}

} // namespace hop::configurator
