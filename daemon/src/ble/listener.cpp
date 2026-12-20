#include "ble/listener.hpp"
#include "ble/socket_watch.hpp"
#include "event/callback.hpp"
#include "hop/log/log.hpp"
#include "hop/transport/ble/kernel_abi.hpp"
#include "hop/transport/ble/l2cap.hpp"
#include <cerrno>
#include <endian.h>
#include <string>
#include <unistd.h>

namespace hop::daemon::ble {
namespace {

namespace kernel = hop::transport::ble::kernel;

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

} // namespace

std::unique_ptr<Listener> Listener::create(sd_event* event, const security::DeviceKey& key,
                                           provisioning::RequestHandler& handler, int& error) {
    const int fd = open_listening_socket();
    if (fd < 0) {
        error = fd;
        return nullptr;
    }

    std::unique_ptr<Listener> listener(new Listener(event, key, handler));
    error = watch_socket(event, &listener->m_listening, fd,
                         event::io_handler<&Listener::on_incoming>, listener.get());
    if (error < 0) {
        return nullptr;
    }

    return listener;
}

Listener::Listener(sd_event* event, const security::DeviceKey& key,
                   provisioning::RequestHandler& handler)
    : m_event(event), m_key(key), m_handler(handler) {}

Listener::~Listener() {
    sd_event_source_disable_unref(m_listening);
}

void Listener::on_incoming(int fd) {
    kernel::sockaddr_l2 peer{};
    socklen_t peer_length = sizeof(peer);
    const int connection =
        accept4(fd, reinterpret_cast<sockaddr*>(&peer), &peer_length, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (connection < 0) {
        if (errno != EAGAIN && errno != EINTR) {
            log::failure("Cannot accept a connection: ", -errno);
        }

        return;
    }

    const std::string address =
        hop::transport::ble::format_address(kernel::from_kernel(peer.l2_bdaddr));

    if (m_connection && m_connection->is_open()) {
        log::message(LOG_INFO, "Rejected a second connection from ", address);
        close(connection);
        return;
    }

    std::uint16_t receive_mtu = 0;
    std::uint16_t send_mtu = 0;
    socklen_t mtu_length = sizeof(receive_mtu);
    if (getsockopt(connection, SOL_BLUETOOTH, kernel::BT_RCVMTU, &receive_mtu, &mtu_length) < 0 ||
        getsockopt(connection, SOL_BLUETOOTH, kernel::BT_SNDMTU, &send_mtu, &mtu_length) < 0) {
        log::failure("Cannot read the connection MTU: ", -errno);
        close(connection);
        return;
    }

    // Replacing a closed connection releases it. The controller only holds a weak pointer, so
    // a late reply for the previous configurator is dropped.
    int error = 0;
    m_connection =
        Connection::create(m_event, connection, receive_mtu, send_mtu, m_key, m_handler, error);
    if (!m_connection) {
        log::failure("Cannot start the connection: ", error);
        return;
    }

    log::message(LOG_INFO, "Configurator connected from ", address);
}

} // namespace hop::daemon::ble
