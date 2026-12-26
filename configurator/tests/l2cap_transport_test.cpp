#include "l2cap_transport.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <gtest/gtest.h>
#include <memory>
#include <stop_token>
#include <sys/socket.h>
#include <unistd.h>

namespace {

using namespace std::chrono_literals;
using hop::configurator::L2capTransport;

/** Runs the transport over a local packet socket in place of a Bluetooth channel. */
class L2capTransportTest : public ::testing::Test {
  protected:
    void SetUp() override {
        std::array<int, 2> fds{};
        ASSERT_EQ(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds.data()), 0);
        transport = std::make_unique<L2capTransport>(fds[0], hop::transport::ble::Mtu{672, 1500});
        m_device  = fds[1];
    }

    void TearDown() override {
        transport.reset();
        close_device();
    }

    /** Close the device end, as a device that leaves would. */
    void close_device() {
        if (m_device >= 0) {
            close(m_device);
            m_device = -1;
        }
    }

    std::unique_ptr<L2capTransport> transport;
    int m_device = -1; // The other end of the socketpair.
};

TEST_F(L2capTransportTest, SendsOnePacket) {
    const std::array<std::uint8_t, 3> packet{1, 2, 3};
    ASSERT_EQ(transport->send_packet(packet), 0);

    std::array<std::uint8_t, 8> received{};
    ASSERT_EQ(recv(m_device, received.data(), received.size(), 0), 3);
    EXPECT_EQ(received[2], 3);
}

TEST_F(L2capTransportTest, ReceivesOnePacketAtATime) {
    const std::array<std::uint8_t, 2> first{1, 2};
    const std::array<std::uint8_t, 3> second{3, 4, 5};
    ASSERT_EQ(send(m_device, first.data(), first.size(), 0), 2);
    ASSERT_EQ(send(m_device, second.data(), second.size(), 0), 3);

    std::array<std::uint8_t, 8> buffer{};
    EXPECT_EQ(transport->receive_packet(buffer, 1s), 2);
    EXPECT_EQ(transport->receive_packet(buffer, 1s), 3);
    EXPECT_EQ(buffer[0], 3);
}

TEST_F(L2capTransportTest, ReportsTheMtus) {
    EXPECT_EQ(transport->max_packet_size(), 672U);
    EXPECT_EQ(transport->max_receive_size(), 1500U);
}

TEST_F(L2capTransportTest, ReportsATimeout) {
    std::array<std::uint8_t, 8> buffer{};
    EXPECT_EQ(transport->receive_packet(buffer, 10ms), -ETIMEDOUT);
}

TEST_F(L2capTransportTest, ReportsAPacketThatDoesNotFit) {
    const std::array<std::uint8_t, 9> packet{};
    ASSERT_EQ(send(m_device, packet.data(), packet.size(), 0), 9);

    std::array<std::uint8_t, 8> buffer{};
    EXPECT_EQ(transport->receive_packet(buffer, 1s), -EMSGSIZE);
}

TEST_F(L2capTransportTest, ReportsThatTheDeviceLeft) {
    close_device();

    std::array<std::uint8_t, 8> buffer{};
    EXPECT_EQ(transport->receive_packet(buffer, 1s), -ECONNRESET);
    EXPECT_EQ(transport->send_packet(buffer), -EPIPE);
}

TEST(L2capTransportClose, CallsOnClosedOnceTheSocketHasClosed) {
    std::array<int, 2> fds{};
    ASSERT_EQ(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds.data()), 0);

    // The device end reads the end of the stream only once the transport's end has closed.
    int calls          = 0;
    bool closed_before = false;
    auto transport     = std::make_unique<L2capTransport>(fds[0], hop::transport::ble::Mtu{}, [&] {
        ++calls;
        std::array<std::uint8_t, 8> buffer{};
        closed_before = recv(fds[1], buffer.data(), buffer.size(), MSG_DONTWAIT) == 0;
    });
    transport.reset();
    close(fds[1]);

    EXPECT_EQ(calls, 1);
    EXPECT_TRUE(closed_before);
}

TEST(L2capTransportCreate, GivesUpWhenStoppedBeforeConnecting) {
    std::stop_source stop;
    stop.request_stop();

    int error   = 0;
    bool called = false;
    EXPECT_EQ(
        L2capTransport::create(
            hop::transport::ble::Address{}, 1s, stop.get_token(), [&] { called = true; }, error),
        nullptr);
    EXPECT_EQ(error, -ECANCELED);

    // No socket was opened, so there is nothing to report.
    EXPECT_FALSE(called);
}

} // namespace
