#include "hop/configurator/tls_transport.hpp"
#include <array>
#include <cerrno>
#include <utility>

namespace hop::configurator {
namespace {

/** Larger than any packet the device sends: its handshake flight is about 225 bytes. */
constexpr std::size_t PACKET_CAPACITY = 1024;

} // namespace

std::unique_ptr<TlsTransport> TlsTransport::create(std::unique_ptr<Transport> channel,
                                                   std::string_view device_id,
                                                   const security::Secret& psk,
                                                   std::chrono::milliseconds timeout, int& error) {
    auto session = security::TlsSession::create(security::TlsRole::Client, device_id, psk, error);
    if (!session) {
        return nullptr;
    }

    std::unique_ptr<TlsTransport> transport(
        new TlsTransport(std::move(channel), std::move(session)));
    const Deadline deadline = std::chrono::steady_clock::now() + timeout;

    int state = transport->m_session->handshake();
    while (true) {
        // After a failure the session has queued an alert, so the device learns why.
        const int sent = transport->send_outgoing();
        if (state < 0) {
            error = state;
            return nullptr;
        }

        if (sent < 0) {
            error = sent;
            return nullptr;
        }

        if (state == 1) {
            error = 0;
            return transport;
        }

        error = transport->receive_into_session(deadline);
        if (error < 0) {
            return nullptr;
        }

        state = transport->m_session->handshake();
    }
}

TlsTransport::TlsTransport(std::unique_ptr<Transport> channel,
                           std::unique_ptr<security::TlsSession> session)
    : m_channel(std::move(channel)), m_session(std::move(session)) {}

int TlsTransport::send_packet(std::span<const std::uint8_t> packet) {
    const int error = m_session->write(packet);
    if (error < 0) {
        return error;
    }

    return send_outgoing();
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

int TlsTransport::send_outgoing() {
    const auto bytes = m_session->take_outgoing();
    if (bytes.empty()) {
        return 0;
    }

    return m_channel->send_packet(bytes);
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
