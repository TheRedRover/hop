#include "ble/connection.hpp"
#include "ble/socket_watch.hpp"
#include "hop/detail/overloaded.hpp"
#include "hop/log/log.hpp"
#include "hop/provisioning/message_codec.hpp"
#include "hop/security/wipe.hpp"
#include "systemd/callback.hpp"
#include <array>
#include <cerrno>
#include <ctime>
#include <sys/socket.h>
#include <variant>

namespace hop::daemon::ble {
namespace {

using hop::provisioning::Reply;
using hop::provisioning::Request;
using systemd::io_handler;
using systemd::time_handler;

/** How late a deadline may fire, in microseconds. The default of 250 ms would stretch short ones.
 */
constexpr std::uint64_t TIMER_ACCURACY_USEC = 1000;

} // namespace

std::shared_ptr<Connection> Connection::create(sd_event* event, int fd,
                                               hop::transport::ble::Mtu mtu,
                                               const hop::security::TlsCredentials& credentials,
                                               provisioning::RequestHandler& handler, int& error,
                                               ConnectionTimeouts timeouts) {
    std::shared_ptr<Connection> connection(new Connection(handler, mtu, timeouts));
    error = watch_socket(event, connection->m_socket, fd, io_handler<&Connection::on_readable>,
                         connection.get());
    if (error < 0) {
        return nullptr;
    }

    // A configurator that never finishes the handshake would keep every other one out.
    error =
        sd_event_add_time_relative(event, connection->m_timer.reset_and_get_address(),
                                   CLOCK_MONOTONIC, timeouts.handshake.count(), TIMER_ACCURACY_USEC,
                                   time_handler<&Connection::on_timeout>, connection.get());
    if (error < 0) {
        return nullptr;
    }

    connection->m_tls = hop::security::TlsSession::create(hop::security::TlsRole::Server,
                                                          credentials, *connection, error);
    if (!connection->m_tls) {
        return nullptr;
    }

    return connection;
}

Connection::Connection(provisioning::RequestHandler& handler, hop::transport::ble::Mtu mtu,
                       ConnectionTimeouts timeouts)
    : m_handler(handler), m_timeouts(timeouts), m_buffer(std::size_t{mtu.max_receive} + 1),
      m_send_mtu(mtu.max_send) {}

void Connection::send(const Reply& reply) {
    if (m_phase != Phase::Authenticated) {
        log::message(LOG_DEBUG, "Dropped a reply: the session is not authenticated");
        return;
    }

    std::array<std::uint8_t, hop::provisioning::MAX_REPLY_SIZE> message{};
    const auto size = hop::provisioning::encode(reply, message);
    if (!size.has_value()) {
        log::message(LOG_ERR, "Cannot encode a reply");
        return;
    }

    const int result = m_tls->send_message(std::span(message.data(), *size));

    // A packet that cannot be sent has already closed the connection in send_packet().
    if (result < 0 && m_phase != Phase::Closed) {
        log::failure("Closed the connection: cannot encrypt a reply: ", result);
        close();
    }
}

bool Connection::is_open() const noexcept {
    return m_phase != Phase::Closed;
}

void Connection::on_readable(int fd) {
    const ssize_t received = recv(fd, m_buffer.data(), m_buffer.size(), 0);
    if (received < 0) {
        if (errno == EAGAIN || errno == EINTR) {
            return;
        }

        log::failure("Closed the connection: cannot receive: ", -errno);
        close();
        return;
    }

    if (received == 0) {
        log::message(LOG_INFO, "Configurator disconnected");
        close();
        return;
    }

    // The alert is out. Whatever the peer still sends only waits for its hangup.
    if (m_phase == Phase::Closing) {
        return;
    }

    const auto length = static_cast<std::size_t>(received);
    if (length == m_buffer.size()) {
        log::message(LOG_WARNING, "Closed the connection: a packet exceeds the MTU");
        close();
        return;
    }

    const int result = m_tls->receive_packet(std::span(m_buffer.data(), length));
    if (result < 0) {
        log::failure("Closed the connection: cannot queue a packet: ", result);
        close();
        return;
    }

    restart_idle_timer();

    if (m_phase == Phase::Handshake) {
        continue_handshake();
    }

    // The configurator may send its first request right after its last handshake packet.
    if (m_phase == Phase::Authenticated) {
        read_requests();
    }
}

void Connection::continue_handshake() {
    const int state = m_tls->continue_handshake();
    if (state < 0) {
        log::failure("The TLS handshake failed: ", state);
        close_after_alert();
        return;
    }

    if (state == 0) {
        return;
    }

    m_phase = Phase::Authenticated;
    restart_idle_timer();
    log::message(LOG_INFO, "Configurator authenticated");
}

void Connection::read_requests() {
    std::array<std::uint8_t, hop::provisioning::MAX_REQUEST_SIZE> message{};

    // A request can close the connection, for example when its reply cannot be sent.
    while (m_phase == Phase::Authenticated) {
        const int length = m_tls->read_message(message);
        if (length == 0) {
            return;
        }

        if (length == -ECONNRESET) {
            log::message(LOG_INFO, "Configurator ended the TLS session");
            close();
            return;
        }

        if (length < 0) {
            log::failure("Cannot decrypt a request: ", length);
            close_after_alert();
            return;
        }

        const auto size    = static_cast<std::size_t>(length);
        const auto request = hop::provisioning::decode_request(std::span(message.data(), size));

        // The message may hold a Wi-Fi passphrase.
        hop::security::wipe_memory(message.data(), size);

        if (!request.has_value()) {
            log::message(LOG_WARNING, "Closed the connection: a record is not a valid request");
            close();
            return;
        }

        dispatch(*request);
    }
}

void Connection::dispatch(const Request& request) {
    // By request type:
    const auto handle = hop::detail::Overloaded{
        [this](const hop::provisioning::Configure& configure) {
            m_handler.handle_configure(configure, weak_from_this());
        },
        [this](const hop::provisioning::GetResult& query) {
            m_handler.handle_get_result(query, weak_from_this());
        },
        [this](const hop::provisioning::Acknowledge& ack) {
            m_handler.handle_acknowledge(ack, weak_from_this());
        },
    };

    std::visit(handle, request);
}

int Connection::send_packet(std::span<const std::uint8_t> packet) {
    if (m_phase == Phase::Closed) {
        return -ENOTCONN;
    }

    // A full queue means the peer stopped reading. Blocking would stall the event loop, so close.
    const int fd     = sd_event_source_get_io_fd(m_socket.get());
    const auto sent  = ::send(fd, packet.data(), packet.size(), MSG_DONTWAIT | MSG_NOSIGNAL);
    const int error  = errno;
    const auto whole = static_cast<ssize_t>(packet.size());

    if (sent != whole) {
        const int result = sent < 0 ? -error : -EMSGSIZE;
        log::failure("Closed the connection: cannot send: ", result);
        close();
        return result;
    }

    restart_idle_timer();
    return 0;
}

std::size_t Connection::max_packet_size() const {
    return m_send_mtu;
}

void Connection::restart_idle_timer() {
    // The handshake keeps its own deadline, so a slow trickle of packets cannot extend it.
    if (m_phase != Phase::Authenticated) {
        return;
    }

    const int result = sd_event_source_set_time_relative(m_timer.get(), m_timeouts.idle.count());
    if (result < 0) {
        log::failure("Closed the connection: cannot restart the idle deadline: ", result);
        close();
    }
}

void Connection::on_timeout() {
    // By phase:
    switch (m_phase) {
        case Phase::Handshake:
            log::message(LOG_WARNING, "Closed the connection: the TLS handshake took too long");
            break;

        case Phase::Authenticated:
            log::message(LOG_WARNING, "Closed the connection: the configurator fell silent");
            break;

        case Phase::Closing:
            log::message(LOG_INFO, "Closed the connection after the TLS alert");
            break;

        case Phase::Closed:
            return;
    }

    close();
}

void Connection::close_after_alert() {
    // Sending the alert may itself have failed and closed the socket.
    if (m_phase == Phase::Closed) {
        return;
    }

    // Closing an L2CAP socket discards the packets it has not transmitted yet, so the
    // configurator would see a bare disconnect instead of the reason.
    m_phase          = Phase::Closing;
    const int result = sd_event_source_set_time_relative(m_timer.get(), m_timeouts.alert.count());
    if (result < 0) {
        close();
    }
}

void Connection::close() {
    m_phase = Phase::Closed;
    m_socket.reset();
    m_timer.reset();
}

} // namespace hop::daemon::ble
