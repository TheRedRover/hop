#include "ble/listener.hpp"
#include "ble/socket_watch.hpp"
#include "hop/log/log.hpp"
#include "hop/systemd/callback.hpp"
#include "hop/transport/ble/address.hpp"
#include "hop/transport/ble/kernel_abi.hpp"
#include "hop/transport/ble/linux_l2cap.hpp"
#include <cerrno>
#include <endian.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

namespace hop::daemon::ble {
namespace {

namespace kernel = hop::transport::ble::kernel;

using systemd::io_handler;

/** Open a non-blocking LE L2CAP socket that listens on the HOP PSM without pairing. */
int open_listening_socket() {
    const int fd =
        socket(AF_BLUETOOTH, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, kernel::BTPROTO_L2CAP);
    if (fd < 0) {
        return -errno;
    }

    // The pre-shared key authenticates the configurator, so the link needs no pairing. Accepted
    // sockets inherit this level.
    const kernel::bt_security security{kernel::BT_SECURITY_LOW, 0};

    kernel::sockaddr_l2 address{};
    address.l2_family      = AF_BLUETOOTH;
    address.l2_psm         = htole16(hop::transport::ble::L2CAP_PSM);
    address.l2_bdaddr_type = kernel::BDADDR_LE_PUBLIC;

    // One configurator at a time, so a backlog of one is enough.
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

std::unique_ptr<Listener> Listener::create(sd_event* event,
                                           const hop::security::TlsCredentials& credentials,
                                           provisioning::RequestHandler& handler, int& error) {
    const int fd = open_listening_socket();
    if (fd < 0) {
        error = fd;
        return nullptr;
    }

    std::unique_ptr<Listener> listener(new Listener(event, credentials, handler));
    error = watch_socket(event, listener->m_socket, fd, io_handler<&Listener::on_incoming>,
                         listener.get());
    if (error < 0) {
        return nullptr;
    }

    return listener;
}

Listener::Listener(sd_event* event, const hop::security::TlsCredentials& credentials,
                   provisioning::RequestHandler& handler)
    : m_event(event), m_credentials(credentials), m_handler(handler) {}

void Listener::on_incoming(int fd) {
    kernel::sockaddr_l2 peer{};
    socklen_t peer_length = sizeof(peer);
    const int peer_socket =
        accept4(fd, reinterpret_cast<sockaddr*>(&peer), &peer_length, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (peer_socket < 0) {
        if (errno != EAGAIN && errno != EINTR) {
            log::failure("Cannot accept a configurator: ", -errno);
        }

        return;
    }

    const std::string address =
        hop::transport::ble::format_address(kernel::from_kernel(peer.l2_bdaddr));

    if (m_connection && m_connection->is_open()) {
        log::message(LOG_INFO, "Turned away a second configurator from ", address);
        close(peer_socket);
        return;
    }

    hop::transport::ble::Mtu mtu;
    if (const int result = hop::transport::ble::read_mtu(peer_socket, mtu); result < 0) {
        log::failure("Cannot read the MTU of a configurator connection: ", result);
        close(peer_socket);
        return;
    }

    // Replacing a closed connection releases it. The controller holds it only weakly, so a late
    // reply to the previous configurator is dropped.
    int error    = 0;
    m_connection = Connection::create(m_event, peer_socket, mtu, m_credentials, m_handler, error);
    if (!m_connection) {
        log::failure("Cannot start a configurator connection: ", error);
        return;
    }

    log::message(LOG_INFO, "Configurator connected from ", address);
}

} // namespace hop::daemon::ble
