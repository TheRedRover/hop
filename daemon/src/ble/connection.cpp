#include "ble/connection.hpp"
#include "ble/socket_watch.hpp"
#include "hop/detail/overloaded.hpp"
#include "hop/log/log.hpp"
#include <array>
#include <cerrno>
#include <optional>
#include <span>
#include <string.h>
#include <sys/socket.h>
#include <utility>
#include <variant>

namespace hop::daemon::ble {
namespace {

/** Fits every reply: the largest is a Result with a 64-bit attempt ID and error code. */
constexpr std::size_t REPLY_CAPACITY = 64;

} // namespace

std::shared_ptr<Connection> Connection::create(sd_event* event, int fd, std::size_t mtu,
                                               provisioning::RequestHandler& handler, int& error) {
    std::shared_ptr<Connection> connection(new Connection(handler, mtu));
    error = watch_socket(event, &connection->m_source, fd, on_readable, connection.get());
    if (error < 0) {
        return nullptr;
    }

    return connection;
}

Connection::Connection(provisioning::RequestHandler& handler, std::size_t mtu)
    : m_handler(handler), m_buffer(mtu + 1) {}

Connection::~Connection() {
    close();
}

void Connection::send(hop::provisioning::Message reply) {
    if (!m_source) {
        log::message(LOG_DEBUG, "Dropped a reply: the connection is closed");
        return;
    }

    std::array<std::uint8_t, REPLY_CAPACITY> packet{};
    // Only these four types are replies. A request is never sent back.
    const auto encode_reply = hop::detail::Overloaded{
        [&packet](const hop::provisioning::Accepted& message) {
            return hop::provisioning::encode(message, packet);
        },
        [&packet](const hop::provisioning::Progress& message) {
            return hop::provisioning::encode(message, packet);
        },
        [&packet](const hop::provisioning::Result& message) {
            return hop::provisioning::encode(message, packet);
        },
        [&packet](const hop::provisioning::Error& message) {
            return hop::provisioning::encode(message, packet);
        },
        [](const auto&) -> std::optional<std::size_t> { return std::nullopt; },
    };

    const auto size = std::visit(encode_reply, reply);

    if (!size) {
        log::message(LOG_ERR, "Cannot encode a reply");
        return;
    }

    // Replies are small, so a full send queue means the peer stopped reading.
    const int fd = sd_event_source_get_io_fd(m_source);
    const auto length = static_cast<ssize_t>(*size);
    if (::send(fd, packet.data(), *size, MSG_DONTWAIT | MSG_NOSIGNAL) != length) {
        log::failure("Cannot send a reply: ", -errno);
        close();
    }
}

bool Connection::is_open() const noexcept {
    return m_source != nullptr;
}

int Connection::on_readable(sd_event_source*, int fd, std::uint32_t, void* userdata) {
    auto* connection = static_cast<Connection*>(userdata);
    auto& buffer = connection->m_buffer;

    const ssize_t received = recv(fd, buffer.data(), buffer.size(), 0);
    if (received < 0) {
        if (errno == EAGAIN || errno == EINTR) {
            return 0;
        }

        log::failure("Connection failed: ", -errno);
        connection->close();
        return 0;
    }

    if (received == 0) {
        log::message(LOG_INFO, "Configurator disconnected");
        connection->close();
        return 0;
    }

    const auto length = static_cast<std::size_t>(received);
    if (length == buffer.size()) {
        log::message(LOG_WARNING, "Closed the connection: the packet exceeds the MTU");
        connection->close();
        return 0;
    }

    auto message = hop::provisioning::decode(std::span(buffer.data(), length));
    // The packet may hold a Wi-Fi password.
    explicit_bzero(buffer.data(), length);

    if (!message) {
        log::message(LOG_WARNING, "Closed the connection: the packet is not a valid message");
        connection->close();
        return 0;
    }

    connection->dispatch(std::move(*message));
    return 0;
}

void Connection::dispatch(hop::provisioning::Message message) {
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
}

} // namespace hop::daemon::ble
