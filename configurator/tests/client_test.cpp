#include "hop/configurator/client.hpp"
#include <array>
#include <cerrno>
#include <deque>
#include <gtest/gtest.h>
#include <type_traits>
#include <vector>

namespace {

using hop::configurator::Client;
using hop::configurator::Transport;
using hop::provisioning::Accepted;
using hop::provisioning::Acknowledge;
using hop::provisioning::Configure;
using hop::provisioning::GetResult;
using hop::provisioning::Message;
using hop::provisioning::Result;
using hop::wifi::PersonalAuth;
using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;
using namespace std::chrono_literals;

using Packet = std::vector<std::uint8_t>;

/** Records sent packets and returns queued packets or errors. */
class FakeTransport final : public Transport {
  public:
    std::size_t max_packet_size() const override {
        return hop::provisioning::MAX_REQUEST_SIZE;
    }

    std::size_t receive_mtu() const override {
        return hop::provisioning::MAX_REPLY_SIZE;
    }

    int send_packet(std::span<const std::uint8_t> packet) override {
        sent.emplace_back(packet.begin(), packet.end());
        return send_error;
    }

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

/** Encode a reply the way the device would. */
template <typename Reply> Packet encode_reply(Reply reply) {
    std::array<std::uint8_t, 64> buffer{};
    const auto size = hop::provisioning::encode(reply, buffer);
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
    EXPECT_EQ(hop::provisioning::decode(transport->sent[0]), Message{make_configure()});
    EXPECT_EQ(hop::provisioning::decode(transport->sent[1]), Message{GetResult{42}});
    EXPECT_EQ(hop::provisioning::decode(transport->sent[2]), Message{Acknowledge{42}});
}

TEST_F(ClientTest, RefusesToSendAReply) {
    static_assert(!std::is_constructible_v<hop::provisioning::Request, Accepted>);
}

TEST_F(ClientTest, RejectsRepliesForAnotherAttempt) {
    transport->incoming.push_back(encode_reply(Accepted{41}));
    transport->incoming.push_back(encode_reply(Result{41, std::nullopt}));
    for (int i = 0; i < 2; ++i) {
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
    transport->incoming.push_back(encode_reply(Accepted{42}));
    transport->incoming.push_back(encode_reply(Result{42, std::nullopt}));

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

TEST_F(ClientTest, RejectsARequestFromTheDevice) {
    std::array<std::uint8_t, 64> buffer{};
    const auto size = hop::provisioning::encode(GetResult{42}, buffer);
    transport->incoming.emplace_back(buffer.begin(),
                                     buffer.begin() + static_cast<std::ptrdiff_t>(size.value()));

    int error = 0;
    EXPECT_EQ(client->receive(42, 1s, error), std::nullopt);
    EXPECT_EQ(error, -EBADMSG);
}

TEST_F(ClientTest, ReportsAnOversizedPacket) {
    transport->incoming.push_back(Packet(65, 0));

    int error = 0;
    EXPECT_EQ(client->receive(42, 1s, error), std::nullopt);
    EXPECT_EQ(error, -EMSGSIZE);
}

} // namespace
