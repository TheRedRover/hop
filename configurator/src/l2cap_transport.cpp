#include "l2cap_transport.hpp"
#include "hop/transport/ble/kernel_abi.hpp"
#include "hop/transport/ble/linux_l2cap.hpp"
#include <algorithm>
#include <cerrno>
#include <endian.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

namespace hop::configurator {
namespace {

namespace kernel = hop::transport::ble::kernel;

using hop::transport::ble::Address;
using hop::transport::ble::Mtu;

using namespace std::chrono_literals;

// How often a connect that is still waiting checks for a stop.
constexpr std::chrono::milliseconds STOP_CHECK_INTERVAL = 200ms;

/** Wait until the socket is ready for the events. Return -ETIMEDOUT if it does not get there. */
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

std::unique_ptr<L2capTransport> L2capTransport::create(const Address& address,
                                                       std::chrono::milliseconds timeout,
                                                       const std::stop_token& stop,
                                                       std::function<void()> on_closed,
                                                       int& error) {
    if (stop.stop_requested()) {
        error = -ECANCELED;
        return nullptr;
    }

    const int fd =
        socket(AF_BLUETOOTH, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, kernel::BTPROTO_L2CAP);
    if (fd < 0) {
        error = -errno;
        return nullptr;
    }

    // From here the transport closes the socket on every failure and calls on_closed. The MTUs
    // come once connected.
    auto transport = std::make_unique<L2capTransport>(fd, Mtu{}, std::move(on_closed));

    // TLS authenticates the device, so the link needs no pairing.
    const kernel::bt_security security{kernel::BT_SECURITY_LOW, 0};

    // Bind to an LE address first. The kernel picks the framing from the source address type,
    // and an unbound socket sends packets that the device drops.
    kernel::sockaddr_l2 local{};
    local.l2_family      = AF_BLUETOOTH;
    local.l2_bdaddr_type = kernel::BDADDR_LE_PUBLIC;

    if (setsockopt(fd, SOL_BLUETOOTH, kernel::BT_SECURITY, &security, sizeof(security)) < 0 ||
        bind(fd, reinterpret_cast<const sockaddr*>(&local), sizeof(local)) < 0) {
        error = -errno;
        return nullptr;
    }

    kernel::sockaddr_l2 remote{};
    remote.l2_family      = AF_BLUETOOTH;
    remote.l2_psm         = htole16(hop::transport::ble::L2CAP_PSM);
    remote.l2_bdaddr      = kernel::to_kernel(address);
    remote.l2_bdaddr_type = kernel::BDADDR_LE_PUBLIC;

    // The socket is non-blocking, so connect() returns at once and the wait enforces the timeout.
    if (connect(fd, reinterpret_cast<const sockaddr*>(&remote), sizeof(remote)) < 0 &&
        errno != EINPROGRESS) {
        error = -errno;
        return nullptr;
    }

    // Wait in short slices, so that a stop ends the wait soon.
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    do {
        if (stop.stop_requested()) {
            error = -ECANCELED;
            return nullptr;
        }

        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        error = wait_for(fd, POLLOUT, std::clamp(remaining, 0ms, STOP_CHECK_INTERVAL));
    } while (error == -ETIMEDOUT && std::chrono::steady_clock::now() < deadline);

    if (error < 0) {
        return nullptr;
    }

    // A finished wait says only that the connect ended. SO_ERROR says how.
    int result              = 0;
    socklen_t result_length = sizeof(result);
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &result, &result_length) < 0) {
        error = -errno;
        return nullptr;
    }

    if (result != 0) {
        error = -result;
        return nullptr;
    }

    error = hop::transport::ble::read_mtu(fd, transport->m_mtu);
    if (error < 0) {
        return nullptr;
    }

    // A blocking send waits while the device has no credits for more packets, instead of
    // failing with EAGAIN. receive_packet() still waits with its own timeout.
    const int flags = fcntl(fd, F_GETFL);
    if (flags < 0 || fcntl(fd, F_SETFL, flags & ~O_NONBLOCK) < 0) {
        error = -errno;
        return nullptr;
    }

    error = 0;
    return transport;
}

L2capTransport::L2capTransport(int fd, Mtu mtu, std::function<void()> on_closed)
    : m_fd(fd), m_mtu(mtu), m_on_closed(std::move(on_closed)) {}

L2capTransport::~L2capTransport() {
    close(m_fd);
    if (m_on_closed) {
        m_on_closed();
    }
}

int L2capTransport::send_packet(std::span<const std::uint8_t> packet) {
    // MSG_NOSIGNAL turns a send after the device left into EPIPE instead of a fatal SIGPIPE.
    if (send(m_fd, packet.data(), packet.size(), MSG_NOSIGNAL) < 0) {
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
    header.msg_iov    = &part;
    header.msg_iovlen = 1;

    const ssize_t received = recvmsg(m_fd, &header, 0);
    if (received < 0) {
        return -errno;
    }

    // HOP never sends an empty packet, so a zero-length read means that the device left.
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
