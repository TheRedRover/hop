#include "hop/configurator/client.hpp"
#include "hop/provisioning/message_codec.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdint>
#include <deque>
#include <gtest/gtest.h>
#include <memory>
#include <optional>
#include <vector>

namespace {

using namespace std::chrono_literals;
using hop::configurator::Client;
using hop::configurator::Transport;
using hop::provisioning::Accepted;
using hop::provisioning::Acknowledge;
using hop::provisioning::Configure;
using hop::provisioning::Error;
using hop::provisioning::ErrorCode;
using hop::provisioning::GetResult;
using hop::provisioning::Idle;
using hop::provisioning::Progress;
using hop::provisioning::ProgressStage;
using hop::provisioning::Reply;
using hop::provisioning::Request;
using hop::provisioning::Result;
using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;

using Packet = std::vector<std::uint8_t>;

/** Records the packets sent and hands out queued ones. */
class FakeTransport final : public Transport {
  public:
    /** Record the packet even when the test makes the send fail. */
    int send_packet(std::span<const std::uint8_t> packet) override {
        sent.emplace_back(packet.begin(), packet.end());
        return send_error;
    }

    /** Allow any request in one packet. */
    [[nodiscard]]
    std::size_t max_packet_size() const override {
        return hop::provisioning::MAX_REQUEST_SIZE;
    }

    /** Allow any reply in one packet. */
    [[nodiscard]]
    std::size_t max_receive_size() const override {
        return hop::provisioning::MAX_REPLY_SIZE;
    }

    /** Hand out the next queued packet, or time out at once if none is left. */
    int receive_packet(std::span<std::uint8_t> buffer, std::chrono::milliseconds) override {
        if (incoming.empty()) {
            return -ETIMEDOUT;
        }

        const Packet packet = incoming.front();
        incoming.pop_front();

        if (packet.size() > buffer.size()) {
            return -EMSGSIZE;
        }

        std::ranges::copy(packet, buffer.begin());
        return static_cast<int>(packet.size());
    }

    std::vector<Packet> sent;    ///< Every packet the client sent.
    std::deque<Packet> incoming; ///< Packets the device sends next.
    int send_error = 0;          ///< What send_packet() returns.
};

/** Encode a message as the device would send it, in either direction. */
template <typename Message>
Packet encode_packet(const Message& message) {
    std::array<std::uint8_t, hop::provisioning::MAX_REQUEST_SIZE> buffer{};
    const std::optional<std::size_t> size = hop::provisioning::encode(message, buffer);
    return {buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(size.value())};
}

Configure make_configure() {
    return {42, WifiCredentials{"hop-dev", "passphrase", PersonalSecurity::Wpa2Wpa3}};
}

class ClientTest : public ::testing::Test {
  protected:
    ClientTest() {
        auto owned = std::make_unique<FakeTransport>();
        transport  = owned.get();
        client     = std::make_unique<Client>(std::move(owned));
    }

    FakeTransport* transport = nullptr; ///< Owned by the client.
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

TEST_F(ClientTest, KeepsInvalidCredentialsOnTheLaptop) {
    Configure request = make_configure();
    request.credentials.ssid.clear();

    EXPECT_EQ(client->send(request), -EINVAL);
    EXPECT_TRUE(transport->sent.empty());
}

TEST_F(ClientTest, ReportsAFailedSend) {
    transport->send_error = -ECONNRESET;

    EXPECT_EQ(client->send(GetResult{42}), -ECONNRESET);
}

TEST_F(ClientTest, ReceivesRepliesInOrder) {
    transport->incoming.push_back(encode_packet(Accepted{42}));
    transport->incoming.push_back(encode_packet(Result{42, std::nullopt}));

    int error = 1;
    EXPECT_EQ(client->receive(42, 1s, error), Reply{Accepted{42}});
    EXPECT_EQ(error, 0);
    EXPECT_EQ(client->receive(42, 1s, error), Reply{(Result{42, std::nullopt})});
    EXPECT_EQ(error, 0);
}

TEST_F(ClientTest, RejectsRepliesAboutAnotherAttemptOrNone) {
    for (const Packet& packet :
         {encode_packet(Accepted{41}), encode_packet(Progress{41, ProgressStage::Connecting}),
          encode_packet(Result{41, std::nullopt}),
          encode_packet(Error{41, ErrorCode::UnknownAttempt}), encode_packet(Idle{})}) {
        transport->incoming.push_back(packet);

        int error = 0;
        EXPECT_EQ(client->receive(42, 1s, error), std::nullopt);
        EXPECT_EQ(error, -EBADMSG);
    }
}

TEST_F(ClientTest, RejectsRequestsFromTheDevice) {
    for (const Packet& packet : {encode_packet(make_configure()), encode_packet(GetResult{42}),
                                 encode_packet(Acknowledge{42})}) {
        transport->incoming.push_back(packet);

        int error = 0;
        EXPECT_EQ(client->receive(42, 1s, error), std::nullopt);
        EXPECT_EQ(error, -EBADMSG);
    }
}

TEST_F(ClientTest, RejectsAMalformedPacket) {
    transport->incoming.push_back(Packet{0xFF, 0x00});

    int error = 0;
    EXPECT_EQ(client->receive(42, 1s, error), std::nullopt);
    EXPECT_EQ(error, -EBADMSG);
}

TEST_F(ClientTest, ReportsATimeout) {
    int error = 0;
    EXPECT_EQ(client->receive(42, 1s, error), std::nullopt);
    EXPECT_EQ(error, -ETIMEDOUT);
}

TEST_F(ClientTest, OffersRoomForTheLargestReplyOnly) {
    transport->incoming.push_back(Packet(hop::provisioning::MAX_REPLY_SIZE + 1, 0));

    int error = 0;
    EXPECT_EQ(client->receive(42, 1s, error), std::nullopt);
    EXPECT_EQ(error, -EMSGSIZE);
}

} // namespace
