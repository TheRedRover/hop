#include "ble/send_buffer.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <numeric>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace {

using hop::daemon::ble::SendBuffer;

/** The largest packet in most tests, small enough that a few bytes take several packets. */
constexpr std::size_t PACKET   = 4;
constexpr std::size_t CAPACITY = 64;

/** Return count distinct bytes, starting at first. */
std::vector<std::uint8_t> make_bytes(std::size_t count, std::uint8_t first = 0) {
    std::vector<std::uint8_t> bytes(count);
    std::iota(bytes.begin(), bytes.end(), first);
    return bytes;
}

/** Sends from one end of a socket pair and reads at the other, as the configurator would. */
class SendBufferTest : public testing::Test {
  protected:
    void SetUp() override {
        std::array<int, 2> fds{};
        ASSERT_EQ(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds.data()), 0);
        device = fds[0];
        peer   = fds[1];
    }

    void TearDown() override {
        close(device);
        if (peer >= 0) {
            close(peer);
        }
    }

    /** Read every packet that has arrived. */
    std::vector<std::vector<std::uint8_t>> receive() {
        std::vector<std::vector<std::uint8_t>> packets;
        std::array<std::uint8_t, CAPACITY> buffer{};
        ssize_t received = 0;
        while ((received = recv(peer, buffer.data(), buffer.size(), MSG_DONTWAIT)) > 0) {
            packets.emplace_back(buffer.begin(), buffer.begin() + received);
        }

        return packets;
    }

    /** Read every packet that has arrived, as one stream. */
    std::vector<std::uint8_t> receive_stream() {
        std::vector<std::uint8_t> stream;
        for (const auto& packet : receive()) {
            stream.insert(stream.end(), packet.begin(), packet.end());
        }

        return stream;
    }

    /**
     * Fill the device's socket until it refuses more, as an L2CAP socket does once the peer
     * has no credits left. Return the number of filler packets.
     */
    std::size_t fill() {
        socklen_t length = sizeof(m_size);
        EXPECT_EQ(getsockopt(device, SOL_SOCKET, SO_SNDBUF, &m_size, &length), 0);

        // The smallest buffer the kernel allows, so that a few packets fill it.
        const int smallest = 1;
        EXPECT_EQ(setsockopt(device, SOL_SOCKET, SO_SNDBUF, &smallest, sizeof(smallest)), 0);

        const std::array<std::uint8_t, 1> filler{};
        std::size_t count = 0;
        while (true) {
            const ssize_t sent = ::send(device, filler.data(), filler.size(), MSG_DONTWAIT);
            if (sent < 0) {
                EXPECT_EQ(errno, EAGAIN);
                return count;
            }
            if (sent == 0) {
                ADD_FAILURE() << "send made no progress";
                return count;
            }

            ++count;
        }
    }

    /** Read the filler packets and give the socket room again. */
    void drain(std::size_t count) {
        std::array<std::uint8_t, 1> byte{};
        for (; count > 0; --count) {
            ASSERT_EQ(recv(peer, byte.data(), byte.size(), MSG_DONTWAIT), 1);
        }

        ASSERT_EQ(setsockopt(device, SOL_SOCKET, SO_SNDBUF, &m_size, sizeof(m_size)), 0);
    }

    int device = -1; ///< The end the buffer sends from.
    int peer   = -1; ///< The configurator's end.

  private:
    int m_size = 0;
};

TEST_F(SendBufferTest, SplitsTheBytesIntoPacketsThatFit) {
    SendBuffer buffer(PACKET, CAPACITY);
    const auto bytes = make_bytes(10);
    ASSERT_EQ(buffer.append(bytes), 0);

    EXPECT_EQ(buffer.send(device), 0);
    EXPECT_TRUE(buffer.empty());

    const auto packets = receive();
    ASSERT_EQ(packets.size(), 3U);
    EXPECT_EQ(packets[0], make_bytes(4, 0));
    EXPECT_EQ(packets[1], make_bytes(4, 4));
    EXPECT_EQ(packets[2], make_bytes(2, 8));
}

TEST_F(SendBufferTest, KeepsTheBytesUntilTheSocketHasRoom) {
    SendBuffer buffer(PACKET, CAPACITY);
    const std::size_t filler = fill();
    ASSERT_GT(filler, 0U);

    ASSERT_EQ(buffer.append(make_bytes(10)), 0);
    EXPECT_EQ(buffer.send(device), 0);
    EXPECT_FALSE(buffer.empty());

    // Bytes added while others wait go out after them.
    ASSERT_EQ(buffer.append(make_bytes(5, 10)), 0);
    drain(filler);

    EXPECT_EQ(buffer.send(device), 0);
    EXPECT_TRUE(buffer.empty());
    EXPECT_EQ(receive_stream(), make_bytes(15));
}

TEST_F(SendBufferTest, ReusesSentSpaceAfterAPartialDrain) {
    // Measure how many one-byte packets fit, then leave the socket buffer small.
    const std::size_t count = fill();
    ASSERT_GT(count, 0U);
    ASSERT_EQ(receive().size(), count);

    SendBuffer buffer(1, count + 1);
    ASSERT_EQ(buffer.append(make_bytes(count + 1)), 0);
    ASSERT_EQ(buffer.send(device), 0);
    ASSERT_FALSE(buffer.empty());
    EXPECT_EQ(receive_stream(), make_bytes(count));

    // One byte still waits. Only the sent prefix can be reused.
    EXPECT_EQ(buffer.append(make_bytes(count + 1)), -ENOBUFS);
    ASSERT_EQ(buffer.append(make_bytes(count, static_cast<std::uint8_t>(count + 1))), 0);
    ASSERT_EQ(buffer.send(device), 0);
    EXPECT_EQ(receive_stream(), make_bytes(count, static_cast<std::uint8_t>(count)));
    ASSERT_EQ(buffer.send(device), 0);
    EXPECT_EQ(receive_stream(), make_bytes(1, static_cast<std::uint8_t>(2 * count)));
    EXPECT_TRUE(buffer.empty());
}

TEST_F(SendBufferTest, RefusesBytesBeyondItsCapacity) {
    SendBuffer buffer(PACKET, 8);
    ASSERT_EQ(buffer.append(make_bytes(6)), 0);

    EXPECT_EQ(buffer.append(make_bytes(3, 6)), -ENOBUFS);
    EXPECT_EQ(buffer.append(make_bytes(2, 6)), 0);

    EXPECT_EQ(buffer.send(device), 0);
    EXPECT_EQ(receive_stream(), make_bytes(8));
}

TEST_F(SendBufferTest, ReportsASocketThatFails) {
    SendBuffer buffer(PACKET, CAPACITY);
    ASSERT_EQ(buffer.append(make_bytes(10)), 0);
    close(peer);
    peer = -1;

    EXPECT_LT(buffer.send(device), 0);
}

TEST_F(SendBufferTest, DropsTheBytesOnClear) {
    SendBuffer buffer(PACKET, CAPACITY);
    ASSERT_EQ(buffer.append(make_bytes(10)), 0);
    buffer.clear();

    EXPECT_TRUE(buffer.empty());
    EXPECT_EQ(buffer.send(device), 0);
    EXPECT_TRUE(receive().empty());
}

} // namespace
