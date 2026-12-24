#include "hop/configurator/tls_transport.hpp"
#include <cerrno>
#include <utility>

namespace hop::configurator {

using hop::security::TlsCredentials;
using hop::security::TlsRole;
using hop::security::TlsSession;

std::unique_ptr<TlsTransport> TlsTransport::create(std::unique_ptr<Transport> channel,
                                                   const TlsCredentials& credentials,
                                                   std::chrono::milliseconds timeout, int& error) {

    std::unique_ptr<TlsTransport> transport(new TlsTransport(std::move(channel)));

    transport->m_session =
        TlsSession::create(TlsRole::Client, credentials, *transport->m_channel, error);

    if (!transport->m_session) {
        return nullptr;
    }

    // The first call sends the ClientHello. Each next one consumes a flight from the device,
    // until the handshake ends one way or the other.
    const Deadline deadline = std::chrono::steady_clock::now() + timeout;
    int state               = transport->m_session->continue_handshake();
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

TlsTransport::TlsTransport(std::unique_ptr<Transport> channel)
    : m_channel(std::move(channel)), m_packet(m_channel->max_receive_size()) {}

int TlsTransport::send_packet(std::span<const std::uint8_t> packet) {
    if (packet.size() > MAX_RECORD_SIZE) {
        return -EMSGSIZE;
    }

    return m_session->send_message(packet);
}

int TlsTransport::receive_packet(std::span<std::uint8_t> buffer,
                                 std::chrono::milliseconds timeout) {
    const Deadline deadline = std::chrono::steady_clock::now() + timeout;

    // A record may span several packets, so feed them in until one is complete.
    while (true) {
        const int length = m_session->read_message(buffer);
        if (length != 0) {
            return length; // A whole record, or an error.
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

    const int length = m_channel->receive_packet(m_packet, remaining);
    if (length < 0) {
        return length;
    }

    return m_session->receive_packet(std::span(m_packet.data(), static_cast<std::size_t>(length)));
}

} // namespace hop::configurator
