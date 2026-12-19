#include "ble/listener.hpp"
#include "ble/kernel_abi.hpp"
#include "hop/log/log.hpp"
#include "hop/transport/ble/l2cap.hpp"
#include <array>
#include <cerrno>
#include <cstdio>
#include <endian.h>
#include <string>
#include <sys/epoll.h>
#include <unistd.h>

namespace hop::daemon::ble {
namespace {

/** Format a device address as AA:BB:CC:DD:EE:FF. */
std::string format_address(const kernel::bdaddr_t& address) {
    std::array<char, 18> text{};
    std::snprintf(text.data(), text.size(), "%02X:%02X:%02X:%02X:%02X:%02X", address.b[5],
                  address.b[4], address.b[3], address.b[2], address.b[1], address.b[0]);
    return text.data();
}

/** Create a non-blocking LE L2CAP socket without link security, bound to the HOP PSM. */
int open_listening_socket() {
    const int fd =
        socket(AF_BLUETOOTH, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, kernel::BTPROTO_L2CAP);
    if (fd < 0) {
        return -errno;
    }

    // Accepted connections inherit the security level.
    const kernel::bt_security security{kernel::BT_SECURITY_LOW, 0};
    kernel::sockaddr_l2 address{};
    address.l2_family = AF_BLUETOOTH;
    address.l2_psm = htole16(hop::transport::ble::L2CAP_PSM);
    address.l2_bdaddr_type = kernel::BDADDR_LE_PUBLIC;

    if (setsockopt(fd, SOL_BLUETOOTH, kernel::BT_SECURITY, &security, sizeof(security)) < 0 ||
        bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) < 0 ||
        listen(fd, 1) < 0) {
        const int error = -errno;
        close(fd);
        return error;
    }

    return fd;
}

/** Watch fd for input and make the source close it. Closes fd itself on failure. */
int watch(sd_event* event, sd_event_source** source, int fd, sd_event_io_handler_t handler,
          void* userdata) {
    int result = sd_event_add_io(event, source, fd, EPOLLIN, handler, userdata);
    if (result < 0) {
        close(fd);
        return result;
    }

    result = sd_event_source_set_io_fd_own(*source, 1);
    if (result < 0) {
        *source = sd_event_source_disable_unref(*source);
        close(fd);
    }

    return result;
}

} // namespace

std::unique_ptr<Listener> Listener::create(sd_event* event, int& error) {
    const int fd = open_listening_socket();
    if (fd < 0) {
        error = fd;
        return nullptr;
    }

    std::unique_ptr<Listener> listener(new Listener());
    error = watch(event, &listener->m_listening, fd, on_incoming, listener.get());
    if (error < 0) {
        return nullptr;
    }

    return listener;
}

Listener::~Listener() {
    close_connection();
    sd_event_source_disable_unref(m_listening);
}

int Listener::on_incoming(sd_event_source* source, int fd, std::uint32_t, void* userdata) {
    auto* listener = static_cast<Listener*>(userdata);

    kernel::sockaddr_l2 peer{};
    socklen_t peer_length = sizeof(peer);
    const int connection =
        accept4(fd, reinterpret_cast<sockaddr*>(&peer), &peer_length, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (connection < 0) {
        if (errno != EAGAIN && errno != EINTR) {
            log::failure("Cannot accept a connection: ", -errno);
        }

        return 0;
    }

    const std::string address = format_address(peer.l2_bdaddr);

    if (listener->m_connection) {
        log::message(LOG_INFO, "Rejected a second connection from ", address);
        close(connection);
        return 0;
    }

    std::uint16_t mtu = 0;
    socklen_t mtu_length = sizeof(mtu);
    if (getsockopt(connection, SOL_BLUETOOTH, kernel::BT_RCVMTU, &mtu, &mtu_length) < 0) {
        log::failure("Cannot read the connection MTU: ", -errno);
        close(connection);
        return 0;
    }

    const int result = watch(sd_event_source_get_event(source), &listener->m_connection, connection,
                             on_readable, listener);
    if (result < 0) {
        log::failure("Cannot watch the connection: ", result);
        return 0;
    }

    listener->m_buffer.resize(mtu);
    log::message(LOG_INFO, "Configurator connected from ", address);
    return 0;
}

int Listener::on_readable(sd_event_source*, int fd, std::uint32_t, void* userdata) {
    auto* listener = static_cast<Listener*>(userdata);

    const ssize_t received = recv(fd, listener->m_buffer.data(), listener->m_buffer.size(), 0);
    if (received < 0) {
        if (errno == EAGAIN || errno == EINTR) {
            return 0;
        }

        log::failure("Connection failed: ", -errno);
        listener->close_connection();
        return 0;
    }

    if (received == 0) {
        log::message(LOG_INFO, "Configurator disconnected");
        listener->close_connection();
        return 0;
    }

    // An echo is small, so a full send queue means the peer stopped reading.
    if (send(fd, listener->m_buffer.data(), received, MSG_DONTWAIT | MSG_NOSIGNAL) != received) {
        log::failure("Cannot echo the packet: ", -errno);
        listener->close_connection();
    }

    return 0;
}

void Listener::close_connection() {
    m_connection = sd_event_source_disable_unref(m_connection);
}

} // namespace hop::daemon::ble
