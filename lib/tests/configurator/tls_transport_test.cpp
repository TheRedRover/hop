#include "hop/configurator/tls_transport.hpp"
#include "hop/configurator/client.hpp"
#include "hop/provisioning/message_codec.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <deque>
#include <functional>
#include <gtest/gtest.h>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace std::chrono_literals;
using hop::configurator::Client;
using hop::configurator::TlsTransport;
using hop::configurator::Transport;
using hop::security::PreSharedKey;
using hop::security::TlsCredentials;
using hop::security::TlsRole;
using hop::security::TlsSession;

using Packet = std::vector<std::uint8_t>;

constexpr std::size_t MTU = 672;

constexpr std::string_view DEVICE_ID = "A7F3B291";
constexpr std::string_view KEY_HEX =
    "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
// The same key with the last bit flipped.
constexpr std::string_view OTHER_KEY_HEX =
    "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1e";

/** Build credentials from a device ID and a key in hex. */
TlsCredentials make_credentials(std::string_view device_id = DEVICE_ID,
                                std::string_view key_hex   = KEY_HEX) {
    return {std::string(device_id), PreSharedKey::parse(key_hex).value()};
}

/** View text as bytes. */
std::span<const std::uint8_t> bytes_of(std::string_view text) {
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

/** Collects what the device sends until the laptop receives it. */
class Outbox final : public hop::transport::PacketSink {
  public:
    /** Queue the packet for the laptop. */
    int send_packet(std::span<const std::uint8_t> packet) override {
        packets.emplace_back(packet.begin(), packet.end());
        return 0;
    }

    /** The laptop accepts packets up to the MTU. */
    [[nodiscard]]
    std::size_t max_packet_size() const override {
        return MTU;
    }

    std::deque<Packet> packets; ///< Packets on their way to the laptop.
};

/**
 * Plays the channel and the device behind it: a TLS server that answers each message with
 * respond(), at once and on the same thread.
 */
class FakeDevice final : public Transport {
  public:
    /** Start the server side with the device's own credentials. */
    explicit FakeDevice(const TlsCredentials& credentials = make_credentials()) {
        int error = 0;
        m_session = TlsSession::create(TlsRole::Server, credentials, m_to_laptop, error);
        EXPECT_NE(m_session, nullptr) << error;
    }

    /** Record the packet and let the device answer it, unless it is silent. */
    int send_packet(std::span<const std::uint8_t> packet) override {
        if (packet.size() > MTU) {
            return -EMSGSIZE;
        }

        sent.emplace_back(packet.begin(), packet.end());
        if (silent) {
            return 0;
        }

        EXPECT_EQ(m_session->receive_packet(packet), 0);
        if (m_session->continue_handshake() == 1) {
            answer_messages();
        }

        return 0;
    }

    /** The device accepts packets up to the MTU. */
    [[nodiscard]]
    std::size_t max_packet_size() const override {
        return MTU;
    }

    /** The device sends packets up to the MTU. */
    [[nodiscard]]
    std::size_t max_receive_size() const override {
        return MTU;
    }

    /** Hand out the next packet of the device, or time out at once if none is left. */
    int receive_packet(std::span<std::uint8_t> buffer, std::chrono::milliseconds) override {
        if (m_to_laptop.packets.empty()) {
            return -ETIMEDOUT;
        }

        const Packet packet = m_to_laptop.packets.front();
        m_to_laptop.packets.pop_front();

        if (packet.size() > buffer.size()) {
            return -EMSGSIZE;
        }

        std::ranges::copy(packet, buffer.begin());
        return static_cast<int>(packet.size());
    }

    /** Build the answer to one decrypted message. Echoes it by default. */
    std::function<Packet(const Packet&)> respond = [](const Packet& message) { return message; };

    std::vector<Packet> sent; ///< Every packet the laptop sent, encrypted.
    bool silent = false;      ///< Ignore the laptop, as a device out of range would.

  private:
    /** Decrypt every complete message and send its answer. */
    void answer_messages() {
        std::array<std::uint8_t, 256> buffer{};
        int length = 0;

        while ((length = m_session->read_message(buffer)) > 0) {
            const Packet message(buffer.begin(), buffer.begin() + length);
            EXPECT_EQ(m_session->send_message(respond(message)), 0);
        }
    }

    Outbox m_to_laptop;
    std::unique_ptr<TlsSession> m_session; // Sends into m_to_laptop, so declared after it.
};

/** Run the handshake over the device, and keep a pointer to it for checks. */
std::unique_ptr<TlsTransport> connect(std::unique_ptr<FakeDevice> device, FakeDevice*& view,
                                      int& error) {
    view = device.get();
    return TlsTransport::create(std::move(device), make_credentials(), 1s, error);
}

TEST(TlsTransport, CarriesEachPacketAsOneRecord) {
    FakeDevice* device = nullptr;
    int error          = 0;
    auto transport     = connect(std::make_unique<FakeDevice>(), device, error);
    ASSERT_NE(transport, nullptr) << error;

    ASSERT_EQ(transport->send_packet(bytes_of("hello")), 0);

    std::array<std::uint8_t, 16> buffer{};
    ASSERT_EQ(transport->receive_packet(buffer, 1s), 5);
    EXPECT_EQ(std::string_view(reinterpret_cast<const char*>(buffer.data()), 5), "hello");
}

TEST(TlsTransport, SendsNoPlaintext) {
    FakeDevice* device = nullptr;
    int error          = 0;
    auto transport     = connect(std::make_unique<FakeDevice>(), device, error);
    ASSERT_NE(transport, nullptr) << error;

    ASSERT_EQ(transport->send_packet(bytes_of("p4ssphrase")), 0);

    for (const Packet& packet : device->sent) {
        const std::string_view text(reinterpret_cast<const char*>(packet.data()), packet.size());
        EXPECT_EQ(text.find("p4ssphrase"), std::string_view::npos);
    }
}

TEST(TlsTransport, RefusesAMessageLargerThanARecord) {
    FakeDevice* device = nullptr;
    int error          = 0;
    auto transport     = connect(std::make_unique<FakeDevice>(), device, error);
    ASSERT_NE(transport, nullptr) << error;

    const Packet message(transport->max_packet_size() + 1, 0);
    EXPECT_EQ(transport->send_packet(message), -EMSGSIZE);
}

TEST(TlsTransport, FailsWhenTheDeviceHasAnotherKey) {
    FakeDevice* device   = nullptr;
    int error            = 0;
    const auto transport = connect(
        std::make_unique<FakeDevice>(make_credentials(DEVICE_ID, OTHER_KEY_HEX)), device, error);

    EXPECT_EQ(transport, nullptr);
    EXPECT_EQ(error, -EPROTO);
}

TEST(TlsTransport, FailsWhenTheDeviceHasAnotherId) {
    FakeDevice* device = nullptr;
    int error          = 0;
    const auto transport =
        connect(std::make_unique<FakeDevice>(make_credentials("B0000000")), device, error);

    EXPECT_EQ(transport, nullptr);
    EXPECT_EQ(error, -EPROTO);
}

TEST(TlsTransport, TimesOutWhenTheDeviceIsSilent) {
    auto silent    = std::make_unique<FakeDevice>();
    silent->silent = true;

    FakeDevice* device   = nullptr;
    int error            = 0;
    const auto transport = connect(std::move(silent), device, error);

    EXPECT_EQ(transport, nullptr);
    EXPECT_EQ(error, -ETIMEDOUT);
}

TEST(TlsTransport, CarriesRequestsAndRepliesOfTheClient) {
    auto fake     = std::make_unique<FakeDevice>();
    fake->respond = [](const Packet&) {
        std::array<std::uint8_t, hop::provisioning::MAX_REPLY_SIZE> buffer{};
        const std::optional<std::size_t> size = hop::provisioning::encode(
            hop::provisioning::Reply{hop::provisioning::Result{7, std::nullopt}}, buffer);
        return Packet(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(size.value()));
    };

    FakeDevice* device = nullptr;
    int error          = 0;
    auto transport     = connect(std::move(fake), device, error);
    ASSERT_NE(transport, nullptr) << error;

    Client client(std::move(transport));
    ASSERT_EQ(client.send(hop::provisioning::GetStatus{}), 0);

    const hop::provisioning::Reply expected = hop::provisioning::Result{7, std::nullopt};
    EXPECT_EQ(client.receive(1s, error), expected) << error;
}

/** An expired deadline must not consume the next packet from the channel. */
TEST(TlsTransport, CanReceiveAfterAnExpiredDeadline) {
    FakeDevice* device = nullptr;
    int error          = 0;
    auto transport     = connect(std::make_unique<FakeDevice>(), device, error);
    ASSERT_NE(transport, nullptr) << error;
    ASSERT_EQ(transport->send_packet(bytes_of("next")), 0);

    Packet buffer(transport->max_receive_size());
    EXPECT_EQ(transport->receive_packet(buffer, 0ms), -ETIMEDOUT);
    ASSERT_EQ(transport->receive_packet(buffer, 1s), 4);
    EXPECT_TRUE(std::ranges::equal(std::span(buffer).first(4), bytes_of("next")));
}

} // namespace
