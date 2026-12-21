#include "hop/configurator/client.hpp"
#include <array>
#include <cerrno>
#include <deque>
#include <gtest/gtest.h>
#include <vector>

namespace {

using hop::configurator::Client;
using hop::configurator::Transport;
using hop::provisioning::Accepted;
using hop::provisioning::Acknowledge;
using hop::provisioning::Configure;
using hop::provisioning::Error;
using hop::provisioning::ErrorCode;
using hop::provisioning::GetResult;
using hop::provisioning::Progress;
using hop::provisioning::ProgressStage;
using hop::provisioning::Request;
using hop::provisioning::Result;
using hop::wifi::PersonalAuth;
using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;
using namespace std::chrono_literals;

using Packet = std::vector<std::uint8_t>;

/** Records sent packets and returns queued packets or errors. */
class FakeTransport final : public Transport {
  public:
    /** Allow a complete provisioning request in one packet. */
    std::size_t max_packet_size() const override {
        return hop::provisioning::MAX_REQUEST_SIZE;
    }

    /** Reserve room for the largest provisioning reply. */
    std::size_t receive_mtu() const override {
        return hop::provisioning::MAX_REPLY_SIZE;
    }

    /** Record the attempted send even when the test injects an error. */
    int send_packet(std::span<const std::uint8_t> packet) override {
        sent.emplace_back(packet.begin(), packet.end());
        return send_error;
    }

    /** Consume one queued packet or simulate a timeout immediately. */
    int receive_packet(std::span<std::uint8_t> buffer, std::chrono::milliseconds) override {
        if (incoming.empty()) {
            return -ETIMEDOUT;
        }

        const Packet packet = incoming.front();
        incoming.pop_front();
        if (packet.size() > buffer.size()) {
            return -EMSGSIZE;
        }

        std::copy(packet.begin(), packet.end(), buffer.begin());
        return static_cast<int>(packet.size());
    }

    std::vector<Packet> sent;
    std::deque<Packet> incoming;
    int send_error = 0;
};

/** Encode a packet from the device, including deliberately invalid directions. */
template <typename T> Packet encode_packet(const T& message) {
    std::array<std::uint8_t, 64> buffer{};
    const auto size = hop::provisioning::encode(message, buffer);
    return Packet(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(size.value()));
}

Configure make_configure() {
    return Configure{
        42,
        WifiCredentials{"hop-dev", PersonalAuth{"testpass", PersonalSecurity::Wpa2Wpa3}},
    };
}

class ClientTest : public testing::Test {
  protected:
    ClientTest() {
        auto owned = std::make_unique<FakeTransport>();
        transport = owned.get();
        client = std::make_unique<Client>(std::move(owned));
    }

    FakeTransport* transport = nullptr;
    std::unique_ptr<Client> client;
};

TEST_F(ClientTest, SendsEachRequestAsOnePacket) {
    EXPECT_EQ(client->send(make_configure()), 0);
    EXPECT_EQ(client->send(GetResult{42}), 0);
    EXPECT_EQ(client->send(Acknowledge{42}), 0);

    ASSERT_EQ(transport->sent.size(), 3U);
    EXPECT_EQ(hop::provisioning::decode_request(transport->sent[0]), Request{make_configure()});
    EXPECT_EQ(hop::provisioning::decode_request(transport->sent[1]), Request{GetResult{42}});
    EXPECT_EQ(hop::provisioning::decode_request(transport->sent[2]), Request{Acknowledge{42}});
}

TEST_F(ClientTest, RejectsRepliesForAnotherAttempt) {
    for (const auto& packet : {encode_packet(Accepted{41}), encode_packet(Result{41, std::nullopt}),
                               encode_packet(Progress{41, ProgressStage::Connecting}),
                               encode_packet(Error{41, ErrorCode::UnknownAttempt})}) {
        transport->incoming.push_back(packet);
        int error = 0;
        EXPECT_FALSE(client->receive(42, 1s, error));
        EXPECT_EQ(error, -EBADMSG);
    }
}

TEST_F(ClientTest, RefusesInvalidWifiSettings) {
    Configure request = make_configure();
    request.credentials.ssid.clear();

    EXPECT_EQ(client->send(request), -EINVAL);
    EXPECT_TRUE(transport->sent.empty());
}

TEST_F(ClientTest, ReportsTheTransportError) {
    transport->send_error = -ECONNRESET;

    EXPECT_EQ(client->send(GetResult{42}), -ECONNRESET);
}

TEST_F(ClientTest, ReceivesRepliesInOrder) {
    transport->incoming.push_back(encode_packet(Accepted{42}));
    transport->incoming.push_back(encode_packet(Result{42, std::nullopt}));

    int error = 1;
    EXPECT_EQ(client->receive(42, 1s, error), hop::provisioning::Reply{Accepted{42}});
    EXPECT_EQ(error, 0);
    EXPECT_EQ(client->receive(42, 1s, error), hop::provisioning::Reply{(Result{42, std::nullopt})});
    EXPECT_EQ(error, 0);
}

TEST_F(ClientTest, ReportsTimeout) {
    int error = 0;
    EXPECT_EQ(client->receive(42, 1s, error), std::nullopt);
    EXPECT_EQ(error, -ETIMEDOUT);
}

TEST_F(ClientTest, RejectsMalformedPacket) {
    transport->incoming.push_back(Packet{0xFF, 0x00});

    int error = 0;
    EXPECT_EQ(client->receive(42, 1s, error), std::nullopt);
    EXPECT_EQ(error, -EBADMSG);
}

TEST_F(ClientTest, RejectsEveryRequestFromTheDevice) {
    for (const auto& packet : {encode_packet(GetResult{42}), encode_packet(Acknowledge{42}),
                               encode_packet(make_configure())}) {
        transport->incoming.push_back(packet);
        int error = 0;
        EXPECT_EQ(client->receive(42, 1s, error), std::nullopt);
        EXPECT_EQ(error, -EBADMSG);
    }
}

TEST_F(ClientTest, ReportsAnOversizedPacket) {
    transport->incoming.push_back(Packet(65, 0));

    int error = 0;
    EXPECT_EQ(client->receive(42, 1s, error), std::nullopt);
    EXPECT_EQ(error, -EMSGSIZE);
}

} // namespace
