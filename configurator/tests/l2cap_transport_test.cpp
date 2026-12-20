#include "hop/configurator/l2cap_transport.hpp"
#include <array>
#include <cerrno>
#include <gtest/gtest.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

using hop::configurator::L2capTransport;
using namespace std::chrono_literals;

/** Runs the transport over a local packet socket in place of a Bluetooth channel. */
class L2capTransportTest : public testing::Test {
  protected:
    void SetUp() override {
        std::array<int, 2> fds{};
        ASSERT_EQ(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds.data()), 0);
        transport = std::make_unique<L2capTransport>(fds[0]);
        m_peer = fds[1];
    }

    void TearDown() override {
        transport.reset();
        close_peer();
    }

    void close_peer() {
        if (m_peer >= 0) {
            close(m_peer);
            m_peer = -1;
        }
    }

    std::unique_ptr<L2capTransport> transport;
    int m_peer = -1;
};

TEST_F(L2capTransportTest, SendsOnePacket) {
    const std::array<std::uint8_t, 3> packet{1, 2, 3};
    ASSERT_EQ(transport->send_packet(packet), 0);

    std::array<std::uint8_t, 8> received{};
    ASSERT_EQ(recv(m_peer, received.data(), received.size(), 0), 3);
    EXPECT_EQ(received[2], 3);
}

TEST_F(L2capTransportTest, ReceivesOnePacketAtATime) {
    const std::array<std::uint8_t, 2> first{1, 2};
    const std::array<std::uint8_t, 3> second{3, 4, 5};
    ASSERT_EQ(send(m_peer, first.data(), first.size(), 0), 2);
    ASSERT_EQ(send(m_peer, second.data(), second.size(), 0), 3);

    std::array<std::uint8_t, 8> buffer{};
    EXPECT_EQ(transport->receive_packet(buffer, 1s), 2);
    EXPECT_EQ(transport->receive_packet(buffer, 1s), 3);
    EXPECT_EQ(buffer[0], 3);
}

TEST_F(L2capTransportTest, ReportsTimeout) {
    std::array<std::uint8_t, 8> buffer{};
    EXPECT_EQ(transport->receive_packet(buffer, 10ms), -ETIMEDOUT);
}

TEST_F(L2capTransportTest, ReportsAPacketThatDoesNotFit) {
    const std::array<std::uint8_t, 9> packet{};
    ASSERT_EQ(send(m_peer, packet.data(), packet.size(), 0), 9);

    std::array<std::uint8_t, 8> buffer{};
    EXPECT_EQ(transport->receive_packet(buffer, 1s), -EMSGSIZE);
}

TEST_F(L2capTransportTest, ReportsThatThePeerLeft) {
    close_peer();

    std::array<std::uint8_t, 8> buffer{};
    EXPECT_EQ(transport->receive_packet(buffer, 1s), -ECONNRESET);
    EXPECT_EQ(transport->send_packet(buffer), -EPIPE);
}

TEST(L2capTransportCreate, RejectsAMalformedAddress) {
    for (const auto* address :
         {"", "B8:27:EB:D6:41", "B8:27:EB:D6:41:8G", "B8-27-EB-D6-41-8F", "B8:27:EB:D6:41:8F:00"}) {
        int error = 0;
        EXPECT_EQ(L2capTransport::create(address, 1s, error), nullptr) << address;
        EXPECT_EQ(error, -EINVAL) << address;
    }
}

} // namespace
