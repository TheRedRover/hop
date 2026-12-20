#include "ble/connection.hpp"
#include "ble/socket_watch.hpp"
#include "event/callback.hpp"
#include "hop/detail/overloaded.hpp"
#include "hop/log/log.hpp"
#include "hop/security/secret.hpp"
#include <array>
#include <cerrno>
#include <span>
#include <sys/socket.h>
#include <utility>
#include <variant>

namespace hop::daemon::ble {

std::shared_ptr<Connection> Connection::create(sd_event* event, int fd, std::size_t receive_mtu,
                                               std::size_t send_mtu, const security::DeviceKey& key,
                                               provisioning::RequestHandler& handler, int& error,
                                               ConnectionTimeouts timeouts) {
    std::shared_ptr<Connection> connection(
        new Connection(handler, receive_mtu, send_mtu, timeouts));
    error = watch_socket(event, &connection->m_source, fd,
                         event::io_handler<&Connection::on_readable>, connection.get());
    if (error < 0) {
        return nullptr;
    }

    // A configurator that never finishes the handshake would block every other one.
    error = sd_event_add_time_relative(
        event, &connection->m_timer, CLOCK_MONOTONIC, timeouts.handshake.count(), 0,
        event::time_handler<&Connection::on_timeout>, connection.get());
    if (error < 0) {
        return nullptr;
    }

    // Every connection starts a fresh TLS session, so nothing carries over from the last one.
    connection->m_tls =
        security::TlsSession::create(security::TlsRole::Server, key, *connection, error);
    if (!connection->m_tls) {
        return nullptr;
    }

    return connection;
}

Connection::Connection(provisioning::RequestHandler& handler, std::size_t receive_mtu,
                       std::size_t send_mtu, ConnectionTimeouts timeouts)
    : m_handler(handler), m_timeouts(timeouts), m_buffer(receive_mtu + 1), m_send_mtu(send_mtu) {}

Connection::~Connection() {
    close();
}

void Connection::send(hop::provisioning::Message reply) {
    if (!m_source || !m_authenticated) {
        log::message(LOG_DEBUG, "Dropped a reply: no authenticated connection");
        return;
    }

    // A request is never sent back.
    if (!hop::provisioning::is_reply(reply)) {
        log::message(LOG_ERR, "Dropped a message that is not a reply");
        return;
    }

    std::array<std::uint8_t, hop::provisioning::MAX_REPLY_SIZE> packet{};
    const auto size = hop::provisioning::encode(reply, packet);
    if (!size) {
        log::message(LOG_ERR, "Cannot encode a reply");
        return;
    }

    const int result = m_tls->send(std::span(packet.data(), *size));
    // When the packet itself cannot be sent, send_packet() has already logged and closed.
    if (result < 0 && m_source) {
        log::failure("Closed the connection: cannot encrypt a reply: ", result);
        close();
    }
}

bool Connection::is_open() const noexcept {
    return m_source != nullptr;
}

void Connection::on_readable(int fd) {
    const ssize_t received = recv(fd, m_buffer.data(), m_buffer.size(), 0);
    if (received < 0) {
        if (errno == EAGAIN || errno == EINTR) {
            return;
        }

        log::failure("Connection failed: ", -errno);
        close();
        return;
    }

    if (received == 0) {
        log::message(LOG_INFO, "Configurator disconnected");
        close();
        return;
    }

    const auto length = static_cast<std::size_t>(received);
    if (length == m_buffer.size()) {
        log::message(LOG_WARNING, "Closed the connection: the packet exceeds the MTU");
        close();
        return;
    }

    restart_idle_timer();
    m_tls->receive(std::span(m_buffer.data(), length));

    if (!m_authenticated) {
        const int state = m_tls->continue_handshake();
        if (state < 0) {
            log::failure("Closed the connection: the TLS handshake failed: ", state);
            close();
            return;
        }

        if (state == 0) {
            return;
        }

        m_authenticated = true;
        restart_idle_timer();
        log::message(LOG_INFO, "Configurator authenticated");
    }

    read_messages();
}

void Connection::read_messages() {
    std::array<std::uint8_t, hop::provisioning::MAX_REQUEST_SIZE> plaintext{};
    // A request may close the connection, so stop then.
    while (m_source) {
        const int length = m_tls->read(plaintext);
        if (length == 0) {
            return;
        }

        if (length == -ECONNRESET) {
            log::message(LOG_INFO, "Configurator ended the TLS session");
            close();
            return;
        }

        if (length < 0) {
            log::failure("Closed the connection: cannot decrypt a message: ", length);
            close();
            return;
        }

        const auto size = static_cast<std::size_t>(length);
        auto message = hop::provisioning::decode(std::span(plaintext.data(), size));
        // The message may hold a Wi-Fi password.
        security::wipe_memory(plaintext.data(), size);

        if (!message) {
            log::message(LOG_WARNING, "Closed the connection: the record is not a valid message");
            close();
            return;
        }

        dispatch(std::move(*message));
    }
}

int Connection::send_packet(std::span<const std::uint8_t> packet) {
    if (!m_source) {
        return -ENOTCONN;
    }

    // Packets are small, so a full send queue means the peer stopped reading.
    const int fd = sd_event_source_get_io_fd(m_source);
    const auto length = static_cast<ssize_t>(packet.size());
    if (::send(fd, packet.data(), packet.size(), MSG_DONTWAIT | MSG_NOSIGNAL) != length) {
        const int error = -errno;
        log::failure("Cannot send to the configurator: ", error);
        close();
        return error;
    }

    restart_idle_timer();
    return 0;
}

std::size_t Connection::max_packet_size() const {
    return m_send_mtu;
}

void Connection::restart_idle_timer() {
    // The handshake keeps its own deadline, so a slow trickle of packets cannot extend it.
    if (!m_authenticated || !m_timer) {
        return;
    }

    const int result = sd_event_source_set_time_relative(m_timer, m_timeouts.idle.count());
    if (result < 0) {
        log::failure("Closed the connection: cannot restart the idle timer: ", result);
        close();
    }
}

void Connection::on_timeout() {
    if (m_authenticated) {
        log::message(LOG_WARNING, "Closed the connection: the configurator fell silent");
    } else {
        log::message(LOG_WARNING, "Closed the connection: the TLS handshake took too long");
    }

    close();
}

void Connection::dispatch(hop::provisioning::Message message) {
    // Pass a request to the handler by its type, and close the connection for any other one.
    const auto handle = hop::detail::Overloaded{
        [this](hop::provisioning::Configure& request) {
            m_handler.handle_configure(std::move(request), weak_from_this());
        },
        [this](hop::provisioning::GetResult& query) {
            m_handler.handle_get_result(query, weak_from_this());
        },
        [this](hop::provisioning::Acknowledge& ack) {
            m_handler.handle_acknowledge(ack, weak_from_this());
        },
        [this](auto&) {
            log::message(LOG_WARNING, "Closed the connection: the message is not a request");
            close();
        },
    };

    std::visit(handle, message);
}

void Connection::close() {
    m_source = sd_event_source_disable_unref(m_source);
    m_timer = sd_event_source_disable_unref(m_timer);
}

} // namespace hop::daemon::ble
