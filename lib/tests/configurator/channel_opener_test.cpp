#include "hop/configurator/channel_opener.hpp"
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <gtest/gtest.h>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace {

using namespace std::chrono_literals;
using hop::configurator::ChannelOpener;
using hop::configurator::Connect;
using hop::configurator::make_connect;
using hop::configurator::Transport;
using hop::security::PreSharedKey;
using hop::security::TlsCredentials;

using Packet = std::vector<std::uint8_t>;

constexpr std::string_view DEVICE_ID = "A7F3B291";
constexpr std::string_view KEY_HEX =
    "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";

// TLS records that carry handshake messages, such as the ClientHello, start with this type.
constexpr std::uint8_t TLS_HANDSHAKE_RECORD = 0x16;

/** What a raw channel saw, kept apart from the channel because TLS takes it over. */
struct ChannelLog {
    std::vector<Packet> sent;                      ///< Every packet sent, in order.
    std::optional<std::chrono::milliseconds> wait; ///< The first receive timeout.
};

/** A raw channel to a device that never answers. */
class SilentChannel final : public Transport {
  public:
    explicit SilentChannel(ChannelLog& log) : m_log(log) {}

    /** Record the packet. */
    int send_packet(std::span<const std::uint8_t> packet) override {
        m_log.sent.emplace_back(packet.begin(), packet.end());
        return 0;
    }

    /** Fit the largest handshake flight of the client. */
    [[nodiscard]]
    std::size_t max_packet_size() const override {
        return 1024;
    }

    /** Fit any packet from the device. */
    [[nodiscard]]
    std::size_t max_receive_size() const override {
        return 1024;
    }

    /** Record the first timeout and time out at once. */
    int receive_packet(std::span<std::uint8_t>, std::chrono::milliseconds timeout) override {
        if (!m_log.wait.has_value()) {
            m_log.wait = timeout;
        }

        return -ETIMEDOUT;
    }

  private:
    ChannelLog& m_log;
};

/** Opens a silent channel, or fails with a set error, and records what it was asked. */
class FakeOpener final : public ChannelOpener {
  public:
    /** Record the request, then fail or open a silent channel. */
    std::unique_ptr<Transport> open(std::string_view device_id, std::stop_token stop,
                                    int& error) override {
        asked_for = std::string(device_id);
        token     = stop;
        if (failure != 0) {
            error = failure;
            return nullptr;
        }

        return std::make_unique<SilentChannel>(log);
    }

    int failure = 0;                      ///< Fail every open with this error.
    std::optional<std::string> asked_for; ///< The device ID of the last open.
    std::stop_token token;                ///< The stop token of the last open.
    ChannelLog log;                       ///< What the opened channels saw.
};

/** The test device's ID and key. */
TlsCredentials make_credentials() {
    return {std::string(DEVICE_ID), PreSharedKey::parse(KEY_HEX).value()};
}

TEST(MakeConnect, OpensTheChannelForTheDeviceWithTheStopToken) {
    FakeOpener opener;
    opener.failure        = -EHOSTDOWN;
    const Connect connect = make_connect(opener, make_credentials(), 1s);
    std::stop_source stopper;

    int error = 0;
    EXPECT_EQ(connect(stopper.get_token(), error), nullptr);
    EXPECT_EQ(error, -EHOSTDOWN);
    EXPECT_EQ(opener.asked_for, DEVICE_ID);

    stopper.request_stop();
    EXPECT_TRUE(opener.token.stop_requested());
}

TEST(MakeConnect, RunsTheHandshakeOverTheChannel) {
    FakeOpener opener;
    const Connect connect = make_connect(opener, make_credentials(), 5s);

    int error = 0;
    EXPECT_EQ(connect({}, error), nullptr);
    EXPECT_EQ(error, -ETIMEDOUT);

    ASSERT_FALSE(opener.log.sent.empty());
    ASSERT_FALSE(opener.log.sent.front().empty());
    EXPECT_EQ(opener.log.sent.front().front(), TLS_HANDSHAKE_RECORD);
    ASSERT_TRUE(opener.log.wait.has_value());
    EXPECT_GT(*opener.log.wait, 0ms);
    EXPECT_LE(*opener.log.wait, 5s);
}

} // namespace
