#include "ble/listener.hpp"
#include "hop/transport/ble/kernel_abi.hpp"
#include "hop/transport/ble/l2cap.hpp"
#include <cerrno>
#include <endian.h>
#include <fcntl.h>
#include <gtest/gtest.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

namespace kernel = hop::transport::ble::kernel;
using hop::daemon::ble::Listener;
using hop::daemon::provisioning::Session;
using hop::security::PreSharedKey;
using hop::security::TlsCredentials;

// Use a kernel-assigned abstract Unix address. No filesystem paths or radio are needed.
sockaddr_un address{};
socklen_t address_length = 0;
int listening_fd         = -1;
int socket_error         = 0;
int bind_error           = 0;
int mtu_error            = 0;

} // namespace

extern "C" int __real_socket(int, int, int);
extern "C" int __real_bind(int, const sockaddr*, socklen_t);

/** Keep the socket type and flags while substituting a local transport. */
extern "C" int __wrap_socket(int domain, int type, int protocol) {
    if (domain != AF_BLUETOOTH) {
        return __real_socket(domain, type, protocol);
    }
    EXPECT_EQ(type, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC);
    EXPECT_EQ(protocol, kernel::BTPROTO_L2CAP);
    if (socket_error) {
        errno = socket_error;
        return -1;
    }
    listening_fd = __real_socket(AF_UNIX, type, 0);
    return listening_fd;
}

/** Verify the Bluetooth security option before binding the substitute socket. */
extern "C" int __wrap_setsockopt(int fd, int level, int name, const void* value, socklen_t size) {
    EXPECT_EQ(fd, listening_fd);
    EXPECT_EQ(level, SOL_BLUETOOTH);
    EXPECT_EQ(name, kernel::BT_SECURITY);
    EXPECT_EQ(size, sizeof(kernel::bt_security));
    EXPECT_EQ(static_cast<const kernel::bt_security*>(value)->level, kernel::BT_SECURITY_LOW);
    return 0;
}

/** Check the requested PSM and let the kernel bind a real local socket. */
extern "C" int __wrap_bind(int fd, const sockaddr* addr, socklen_t size) {
    EXPECT_EQ(fd, listening_fd);
    EXPECT_EQ(size, sizeof(kernel::sockaddr_l2));
    const auto* le = reinterpret_cast<const kernel::sockaddr_l2*>(addr);
    EXPECT_EQ(le->l2_family, AF_BLUETOOTH);
    EXPECT_EQ(le16toh(le->l2_psm), hop::transport::ble::L2CAP_PSM);
    EXPECT_EQ(le->l2_bdaddr_type, kernel::BDADDR_LE_PUBLIC);
    if (bind_error) {
        errno = bind_error;
        return -1;
    }
    address.sun_family = AF_UNIX;
    auto* local        = reinterpret_cast<sockaddr*>(&address);
    if (__real_bind(fd, local, sizeof(sa_family_t)) < 0) {
        return -1;
    }
    address_length = sizeof(address);
    return getsockname(fd, local, &address_length);
}

/** Supply the negotiated MTUs for each accepted connection. */
extern "C" int __wrap_getsockopt(int, int level, int name, void* value, socklen_t* size) {
    EXPECT_EQ(level, SOL_BLUETOOTH);
    EXPECT_TRUE(name == kernel::BT_SNDMTU || name == kernel::BT_RCVMTU);
    if (mtu_error || *size != sizeof(std::uint16_t)) {
        errno = mtu_error ? mtu_error : EINVAL;
        return -1;
    }
    *static_cast<std::uint16_t*>(value) = 672;
    return 0;
}

namespace {

/** No client in these tests sends a TLS handshake. */
class ListenerTest : public testing::Test, public hop::daemon::provisioning::RequestHandler {
  protected:
    void SetUp() override {
        socket_error = bind_error = mtu_error = 0;
        ASSERT_GE(sd_event_new(loop.reset_and_get_address()), 0);
    }

    /** Open a client and dispatch the pending accept on the real event loop. */
    void join(int& peer) {
        peer = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
        ASSERT_GE(peer, 0);
        ASSERT_EQ(connect(peer, reinterpret_cast<sockaddr*>(&address), address_length), 0);
        ASSERT_GT(sd_event_run(loop.get(), 500'000), 0);
    }

    /** Return zero after a hangup or -EAGAIN while the handshake is pending. */
    int probe(int peer) {
        char byte;
        const auto count = recv(peer, &byte, 1, MSG_DONTWAIT);
        return count < 0 ? -errno : static_cast<int>(count);
    }

    void TearDown() override {
        for (int peer : {first, second, third}) {
            if (peer >= 0) {
                close(peer);
            }
        }
    }

    void handle_configure(const hop::provisioning::Configure&, std::weak_ptr<Session>) override {
        FAIL();
    }
    void handle_get_status(std::weak_ptr<Session>) override {
        FAIL();
    }
    void handle_acknowledge(hop::provisioning::Acknowledge, std::weak_ptr<Session>) override {
        FAIL();
    }

    hop::systemd::EventLoop loop;
    TlsCredentials credentials{"A7F3B291", PreSharedKey::parse(std::string(64, 'a')).value()};
    int error  = 0;
    int first  = -1;
    int second = -1;
    int third  = -1;
};

TEST_F(ListenerTest, ReportsAnUnavailableBluetoothStack) {
    socket_error = EAFNOSUPPORT;
    EXPECT_FALSE(Listener::create(loop.get(), credentials, *this, error));
    EXPECT_EQ(error, -EAFNOSUPPORT);
}

TEST_F(ListenerTest, ReleasesTheSocketWhenThePsmIsBusy) {
    bind_error = EADDRINUSE;
    EXPECT_FALSE(Listener::create(loop.get(), credentials, *this, error));
    EXPECT_EQ(error, -EADDRINUSE);
    const int result     = fcntl(listening_fd, F_GETFD);
    const int error_code = result < 0 ? errno : 0;
    EXPECT_EQ(error_code, EBADF);
}

TEST_F(ListenerTest, RejectsACompetingClientUntilTheFirstDisconnects) {
    auto listener = Listener::create(loop.get(), credentials, *this, error);
    ASSERT_NE(listener, nullptr) << error;
    ASSERT_NO_FATAL_FAILURE(join(first));
    ASSERT_NO_FATAL_FAILURE(join(second));
    EXPECT_EQ(probe(second), 0);
    EXPECT_EQ(probe(first), -EAGAIN);

    close(first);
    first = -1;
    ASSERT_GT(sd_event_run(loop.get(), 500'000), 0);
    ASSERT_NO_FATAL_FAILURE(join(third));
    EXPECT_EQ(probe(third), -EAGAIN);
    listener.reset();
    EXPECT_EQ(probe(third), 0);
}

TEST_F(ListenerTest, AcceptsAnotherClientAfterMtuLookupFails) {
    auto listener = Listener::create(loop.get(), credentials, *this, error);
    ASSERT_NE(listener, nullptr) << error;
    mtu_error = ENOTCONN;
    ASSERT_NO_FATAL_FAILURE(join(first));
    EXPECT_EQ(probe(first), 0);
    mtu_error = 0;
    ASSERT_NO_FATAL_FAILURE(join(second));
    EXPECT_EQ(probe(second), -EAGAIN);
}

} // namespace
