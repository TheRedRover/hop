#include "hop/configurator/l2cap_transport.hpp"
#include "hop/transport/ble/kernel_abi.hpp"
#include "hop/transport/ble/l2cap.hpp"
#include <cerrno>
#include <cstddef>
#include <endian.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace hop::configurator {
namespace {

namespace kernel = hop::transport::ble::kernel;

/** Wait for socket activity or an error. Return -ETIMEDOUT if the deadline expires. */
int wait_for(int fd, short events, std::chrono::milliseconds timeout) {
    pollfd watched{fd, events, 0};
    const int ready = poll(&watched, 1, static_cast<int>(timeout.count()));
    if (ready < 0) {
        return -errno;
    }

    if (ready == 0) {
        return -ETIMEDOUT;
    }

    return 0;
}

} // namespace

std::unique_ptr<L2capTransport> L2capTransport::create(const hop::transport::ble::Address& address,
                                                       std::chrono::milliseconds timeout,
                                                       int& error) {
    const int fd =
        socket(AF_BLUETOOTH, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, kernel::BTPROTO_L2CAP);
    if (fd < 0) {
        error = -errno;
        return nullptr;
    }

    // From here the transport closes the socket on every failure.
    auto transport = std::make_unique<L2capTransport>(fd, 0, 0);

    // Bind to an LE address before connecting. The kernel picks the framing from the source
    // address type, and an unbound socket sends packets the device drops.
    kernel::sockaddr_l2 local{};
    local.l2_family = AF_BLUETOOTH;
    local.l2_bdaddr_type = kernel::BDADDR_LE_PUBLIC;

    kernel::sockaddr_l2 remote{};
    remote.l2_family = AF_BLUETOOTH;
    remote.l2_psm = htole16(hop::transport::ble::L2CAP_PSM);
    remote.l2_bdaddr = kernel::to_kernel(address);
    remote.l2_bdaddr_type = kernel::BDADDR_LE_PUBLIC;

    // HOP authenticates the peer over TLS and does not require Bluetooth pairing.
    const kernel::bt_security security{kernel::BT_SECURITY_LOW, 0};

    if (setsockopt(fd, SOL_BLUETOOTH, kernel::BT_SECURITY, &security, sizeof(security)) < 0 ||
        bind(fd, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) < 0) {
        error = -errno;
        return nullptr;
    }

    // A non-blocking connect lets the wait below enforce the timeout.
    if (connect(fd, reinterpret_cast<const sockaddr*>(&remote), sizeof(remote)) < 0 &&
        errno != EINPROGRESS) {
        error = -errno;
        return nullptr;
    }

    error = wait_for(fd, POLLOUT, timeout);
    if (error < 0) {
        return nullptr;
    }

    int result = 0;
    socklen_t result_length = sizeof(result);
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &result, &result_length) < 0) {
        error = -errno;
        return nullptr;
    }

    if (result != 0) {
        error = -result;
        return nullptr;
    }

    socklen_t length = sizeof(transport->m_send_mtu);
    if (getsockopt(fd, SOL_BLUETOOTH, kernel::BT_SNDMTU, &transport->m_send_mtu, &length) < 0 ||
        getsockopt(fd, SOL_BLUETOOTH, kernel::BT_RCVMTU, &transport->m_receive_mtu, &length) < 0) {
        error = -errno;
        return nullptr;
    }

    if (!transport->m_send_mtu || !transport->m_receive_mtu) {
        error = -EPROTO;
        return nullptr;
    }

    // Later calls block. receive_packet() still waits with a timeout.
    const int flags = fcntl(fd, F_GETFL);
    if (flags < 0 || fcntl(fd, F_SETFL, flags & ~O_NONBLOCK) < 0) {
        error = -errno;
        return nullptr;
    }

    error = 0;
    return transport;
}

L2capTransport::L2capTransport(int fd, std::uint16_t send_mtu, std::uint16_t receive_mtu)
    : m_fd(fd), m_send_mtu(send_mtu), m_receive_mtu(receive_mtu) {}

L2capTransport::~L2capTransport() {
    close(m_fd);
}

std::size_t L2capTransport::max_packet_size() const {
    return m_send_mtu;
}

int L2capTransport::send_packet(std::span<const std::uint8_t> packet) {
    if (::send(m_fd, packet.data(), packet.size(), MSG_NOSIGNAL) < 0) {
        return -errno;
    }

    return 0;
}

int L2capTransport::receive_packet(std::span<std::uint8_t> buffer,
                                   std::chrono::milliseconds timeout) {
    const int ready = wait_for(m_fd, POLLIN, timeout);
    if (ready < 0) {
        return ready;
    }

    iovec part{buffer.data(), buffer.size()};
    msghdr header{};
    header.msg_iov = &part;
    header.msg_iovlen = 1;

    const ssize_t received = recvmsg(m_fd, &header, 0);
    if (received < 0) {
        return -errno;
    }

    // HOP never sends empty packets, so treat a zero-length read as a disconnect.
    if (received == 0) {
        return -ECONNRESET;
    }

    // The kernel drops the rest of a packet that does not fit.
    if ((header.msg_flags & MSG_TRUNC) != 0) {
        return -EMSGSIZE;
    }

    return static_cast<int>(received);
}

} // namespace hop::configurator
