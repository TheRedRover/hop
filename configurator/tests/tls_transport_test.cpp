#include "hop/configurator/tls_transport.hpp"
#include "hop/configurator/client.hpp"
#include "test_support.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <functional>
#include <gtest/gtest.h>
#include <string>
#include <string_view>
#include <vector>

namespace {

using hop::configurator::Client;
using hop::configurator::TlsTransport;
using hop::configurator::Transport;
using hop::security::DeviceKey;
using hop::security::TlsRole;
using hop::security::TlsSession;
using hop::test::bytes_of;
using hop::test::DEVICE_ID;
using hop::test::make_key;
using hop::test::OTHER_SECRET_HEX;
using hop::test::Outbox;
using hop::test::Packet;
using namespace std::chrono_literals;

constexpr std::size_t MTU = 672;

/** Plays the device: a TLS server that answers each message with respond(). */
class FakeDevice final : public Transport {
  public:
    /** Set up the server side of an in-memory TLS exchange. */
    explicit FakeDevice(const DeviceKey& key = make_key()) {
        m_to_client.limit = MTU;
        int error = 0;
        m_session = TlsSession::create(TlsRole::Server, key, m_to_client, error);
    }

    /** The largest packet the simulated device accepts. */
    std::size_t max_packet_size() const override {
        return MTU;
    }

    /** Return the limit for packets travelling back to the client. */
    std::size_t receive_mtu() const override {
        return m_to_client.limit;
    }

    /** Record client traffic and let the simulated device answer unless silenced. */
    int send_packet(std::span<const std::uint8_t> packet) override {
        if (packet.size() > MTU) {
            return -EMSGSIZE;
        }

        sent.emplace_back(packet.begin(), packet.end());
        if (silent) {
            return 0;
        }

        m_session->receive(packet);
        if (m_session->continue_handshake() == 1) {
            answer_messages();
        }

        return 0;
    }

    /** Read one server packet or simulate a timeout if the queue is empty. */
    int receive_packet(std::span<std::uint8_t> buffer, std::chrono::milliseconds) override {
        if (m_to_client.packets.empty()) {
            return -ETIMEDOUT;
        }

        const Packet packet = m_to_client.packets.front();
        m_to_client.packets.pop_front();
        if (packet.size() > buffer.size()) {
            return -EMSGSIZE;
        }

        std::copy(packet.begin(), packet.end(), buffer.begin());
        return static_cast<int>(packet.size());
    }

    /** Builds the reply to one decrypted message. Echoes it by default. */
    std::function<Packet(const Packet&)> respond = [](const Packet& message) { return message; };
    std::vector<Packet> sent;
    bool silent = false;

  private:
    void answer_messages() {
        std::array<std::uint8_t, 256> buffer{};
        int length = 0;
        while ((length = m_session->read(buffer)) > 0) {
            const Packet message(buffer.begin(), buffer.begin() + length);
            ASSERT_EQ(m_session->send(respond(message)), 0);
        }
    }

    /** Holds what the device sends until the client receives it. */
    Outbox m_to_client;
    std::unique_ptr<TlsSession> m_session;
};

/** Connect over a fake device and keep a pointer to it for inspection. */
std::unique_ptr<TlsTransport> connect(std::unique_ptr<FakeDevice> device, FakeDevice*& view,
                                      int& error) {
    view = device.get();
    return TlsTransport::create(std::move(device), make_key(), 1s, error);
}

TEST(TlsTransport, CarriesEachPacketAsOneRecord) {
    FakeDevice* device = nullptr;
    int error = 0;
    auto transport = connect(std::make_unique<FakeDevice>(), device, error);
    ASSERT_NE(transport, nullptr) << error;

    ASSERT_EQ(transport->send_packet(bytes_of("hello")), 0);

    std::array<std::uint8_t, 16> buffer{};
    ASSERT_EQ(transport->receive_packet(buffer, 1s), 5);
    EXPECT_EQ(std::string_view(reinterpret_cast<const char*>(buffer.data()), 5), "hello");
}

TEST(TlsTransport, SendsNoPlaintext) {
    FakeDevice* device = nullptr;
    int error = 0;
    auto transport = connect(std::make_unique<FakeDevice>(), device, error);
    ASSERT_NE(transport, nullptr) << error;

    ASSERT_EQ(transport->send_packet(bytes_of("p4ssphrase")), 0);

    for (const Packet& packet : device->sent) {
        const std::string_view text(reinterpret_cast<const char*>(packet.data()), packet.size());
        EXPECT_EQ(text.find("p4ssphrase"), std::string_view::npos);
    }
}

TEST(TlsTransport, FailsWithAnotherSecret) {
    FakeDevice* device = nullptr;
    int error = 0;
    auto transport =
        connect(std::make_unique<FakeDevice>(make_key(DEVICE_ID, OTHER_SECRET_HEX)), device, error);
    EXPECT_EQ(transport, nullptr);
    EXPECT_EQ(error, -EPROTO);
}

TEST(TlsTransport, FailsForAnotherDevice) {
    FakeDevice* device = nullptr;
    int error = 0;
    auto transport = connect(std::make_unique<FakeDevice>(make_key("B0000000")), device, error);
    EXPECT_EQ(transport, nullptr);
    EXPECT_EQ(error, -EPROTO);
}

TEST(TlsTransport, TimesOutWhenTheDeviceIsSilent) {
    auto silent = std::make_unique<FakeDevice>();
    silent->silent = true;

    FakeDevice* device = nullptr;
    int error = 0;
    auto transport = connect(std::move(silent), device, error);
    EXPECT_EQ(transport, nullptr);
    EXPECT_EQ(error, -ETIMEDOUT);
}

TEST(TlsTransport, CarriesClientRequestsAndReplies) {
    auto fake = std::make_unique<FakeDevice>();
    fake->respond = [](const Packet&) {
        std::array<std::uint8_t, 64> buffer{};
        const auto size = hop::provisioning::encode(
            hop::provisioning::Error{7, hop::provisioning::ErrorCode::UnknownAttempt}, buffer);
        return Packet(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(*size));
    };

    FakeDevice* device = nullptr;
    int error = 0;
    auto transport = connect(std::move(fake), device, error);
    ASSERT_NE(transport, nullptr) << error;

    Client client(std::move(transport));
    ASSERT_EQ(client.send(hop::provisioning::GetResult{7}), 0);

    const auto reply = client.receive(7, 1s, error);
    const hop::provisioning::Reply expected =
        hop::provisioning::Error{7, hop::provisioning::ErrorCode::UnknownAttempt};
    EXPECT_EQ(reply, expected) << error;
}

} // namespace
