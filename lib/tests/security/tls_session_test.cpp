#include "hop/security/tls_session.hpp"
#include "hop/security/setup_secret.hpp"
#include <array>
#include <cerrno>
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace {

using hop::security::DeviceKey;
using hop::security::parse_setup_secret;
using hop::security::TlsRole;
using hop::security::TlsSession;

using Packet = std::vector<std::uint8_t>;

constexpr std::string_view DEVICE_ID = "A7F3B291";
constexpr std::string_view SECRET_HEX =
    "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
/** The same secret with the last bit flipped. */
constexpr std::string_view OTHER_SECRET_HEX =
    "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1e";

/** Collects the packets a session sends. */
class Outbox final : public hop::transport::PacketSink {
  public:
    int send_packet(std::span<const std::uint8_t> packet) override {
        packets.emplace_back(packet.begin(), packet.end());
        return 0;
    }

    /** Hand every collected packet to the other session. */
    void deliver_to(TlsSession& peer) {
        for (const Packet& packet : packets) {
            peer.receive(packet);
        }

        packets.clear();
    }

    std::vector<Packet> packets;
};

DeviceKey make_key(std::string_view device_id = DEVICE_ID,
                   std::string_view secret_hex = SECRET_HEX) {
    return DeviceKey{std::string(device_id), std::move(*parse_setup_secret(secret_hex))};
}

std::unique_ptr<TlsSession> make_session(TlsRole role, Outbox& outbox,
                                         const DeviceKey& key = make_key()) {
    int error = 0;
    auto session = TlsSession::create(role, key, outbox, error);
    EXPECT_NE(session, nullptr) << error;
    return session;
}

std::span<const std::uint8_t> bytes_of(std::string_view text) {
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

/** Handshake results of both sides. */
struct Outcome {
    int client = 0;
    int server = 0;
};

/** Plays both peers: the packets of each session go to the other one. */
class TlsSessionTest : public testing::Test {
  protected:
    /** Pass the handshake flights between the sessions until both finish or one fails. */
    Outcome run_handshake() {
        Outcome outcome{client->continue_handshake(), 0};
        for (int flight = 0; flight < 4; ++flight) {
            client_outbox.deliver_to(*server);
            outcome.server = server->continue_handshake();
            server_outbox.deliver_to(*client);
            outcome.client = client->continue_handshake();

            const bool failed = outcome.client < 0 || outcome.server < 0;
            if (failed || (outcome.client == 1 && outcome.server == 1)) {
                break;
            }
        }

        return outcome;
    }

    void establish() {
        const Outcome outcome = run_handshake();
        ASSERT_EQ(outcome.client, 1);
        ASSERT_EQ(outcome.server, 1);
    }

    Outbox client_outbox;
    Outbox server_outbox;
    std::unique_ptr<TlsSession> client = make_session(TlsRole::Client, client_outbox);
    std::unique_ptr<TlsSession> server = make_session(TlsRole::Server, server_outbox);
};

TEST_F(TlsSessionTest, CompletesTheHandshakeWithTheSameSecret) {
    establish();

    EXPECT_TRUE(client->has_forward_secrecy());
    EXPECT_TRUE(server->has_forward_secrecy());
}

TEST_F(TlsSessionTest, FailsWithAnotherSecret) {
    server = make_session(TlsRole::Server, server_outbox, make_key(DEVICE_ID, OTHER_SECRET_HEX));

    const Outcome outcome = run_handshake();
    EXPECT_EQ(outcome.server, -EPROTO);
    EXPECT_EQ(outcome.client, -EPROTO);
}

TEST_F(TlsSessionTest, FailsForAnotherDevice) {
    client = make_session(TlsRole::Client, client_outbox, make_key("B0000000"));

    const Outcome outcome = run_handshake();
    EXPECT_EQ(outcome.server, -EPROTO);
    EXPECT_EQ(outcome.client, -EPROTO);
}

TEST_F(TlsSessionTest, RefusesToSendBeforeTheHandshake) {
    EXPECT_EQ(client->send(bytes_of("early")), -EPROTO);
    EXPECT_TRUE(client_outbox.packets.empty());
}

TEST_F(TlsSessionTest, KeepsMessageBoundariesBothWays) {
    establish();

    ASSERT_EQ(client->send(bytes_of("one")), 0);
    ASSERT_EQ(client->send(bytes_of("three")), 0);
    client_outbox.deliver_to(*server);

    std::array<std::uint8_t, 16> buffer{};
    EXPECT_EQ(server->read(buffer), 3);
    EXPECT_EQ(server->read(buffer), 5);
    EXPECT_EQ(std::string_view(reinterpret_cast<const char*>(buffer.data()), 5), "three");
    EXPECT_EQ(server->read(buffer), 0);

    ASSERT_EQ(server->send(bytes_of("reply")), 0);
    server_outbox.deliver_to(*client);
    EXPECT_EQ(client->read(buffer), 5);
}

TEST_F(TlsSessionTest, HidesTheMessageOnTheWire) {
    establish();

    ASSERT_EQ(client->send(bytes_of("p4ssphrase")), 0);

    ASSERT_EQ(client_outbox.packets.size(), 1U);
    const Packet& wire = client_outbox.packets[0];
    const std::string_view text(reinterpret_cast<const char*>(wire.data()), wire.size());
    EXPECT_EQ(text.find("p4ssphrase"), std::string_view::npos);
}

TEST_F(TlsSessionTest, RejectsATamperedRecord) {
    establish();

    ASSERT_EQ(client->send(bytes_of("message")), 0);
    client_outbox.packets.back().back() ^= 0x01;
    client_outbox.deliver_to(*server);

    std::array<std::uint8_t, 16> buffer{};
    EXPECT_EQ(server->read(buffer), -EPROTO);
}

TEST_F(TlsSessionTest, ReportsAMessageThatDoesNotFit) {
    establish();

    ASSERT_EQ(client->send(bytes_of("too long")), 0);
    client_outbox.deliver_to(*server);

    std::array<std::uint8_t, 4> buffer{};
    EXPECT_EQ(server->read(buffer), -EMSGSIZE);
}

TEST_F(TlsSessionTest, StartsAFreshSessionAfterReconnecting) {
    establish();
    ASSERT_EQ(client->send(bytes_of("old")), 0);
    const Packet old_record = client_outbox.packets.back();
    client_outbox.packets.clear();

    // A new connection: both sides start over with the same secret.
    client = make_session(TlsRole::Client, client_outbox);
    server = make_session(TlsRole::Server, server_outbox);
    establish();

    // A record from the previous session is not accepted in the new one.
    server->receive(old_record);
    std::array<std::uint8_t, 16> buffer{};
    EXPECT_EQ(server->read(buffer), -EPROTO);
}

} // namespace
