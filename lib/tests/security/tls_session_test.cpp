#include "hop/security/tls_session.hpp"
#include "hop/security/setup_secret.hpp"
#include <array>
#include <cerrno>
#include <gtest/gtest.h>
#include <memory>
#include <string_view>
#include <vector>

namespace {

using hop::security::parse_setup_secret;
using hop::security::Secret;
using hop::security::TlsRole;
using hop::security::TlsSession;

constexpr std::string_view DEVICE_ID = "A7F3B291";
constexpr std::string_view SECRET_HEX =
    "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
/** The same secret with the last bit flipped. */
constexpr std::string_view OTHER_SECRET_HEX =
    "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1e";

std::unique_ptr<TlsSession> make_session(TlsRole role, std::string_view device_id = DEVICE_ID,
                                         std::string_view secret_hex = SECRET_HEX) {
    const auto secret = parse_setup_secret(secret_hex);
    int error = 0;
    auto session = TlsSession::create(role, device_id, *secret, error);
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

/** Pass the handshake flights between the two sessions until both finish or one fails. */
Outcome run_handshake(TlsSession& client, TlsSession& server) {
    Outcome outcome{client.handshake(), 0};
    for (int flight = 0; flight < 4; ++flight) {
        server.receive(client.take_outgoing());
        outcome.server = server.handshake();
        client.receive(server.take_outgoing());
        outcome.client = client.handshake();

        const bool failed = outcome.client < 0 || outcome.server < 0;
        if (failed || (outcome.client == 1 && outcome.server == 1)) {
            break;
        }
    }

    return outcome;
}

class TlsSessionTest : public testing::Test {
  protected:
    void establish() {
        const Outcome outcome = run_handshake(*client, *server);
        ASSERT_EQ(outcome.client, 1);
        ASSERT_EQ(outcome.server, 1);
    }

    std::unique_ptr<TlsSession> client = make_session(TlsRole::Client);
    std::unique_ptr<TlsSession> server = make_session(TlsRole::Server);
};

TEST_F(TlsSessionTest, CompletesTheHandshakeWithTheSameSecret) {
    establish();

    EXPECT_TRUE(client->has_forward_secrecy());
    EXPECT_TRUE(server->has_forward_secrecy());
}

TEST_F(TlsSessionTest, FailsWithAnotherSecret) {
    server = make_session(TlsRole::Server, DEVICE_ID, OTHER_SECRET_HEX);

    const Outcome outcome = run_handshake(*client, *server);
    EXPECT_EQ(outcome.server, -EPROTO);
    EXPECT_EQ(outcome.client, -EPROTO);
}

TEST_F(TlsSessionTest, FailsForAnotherDevice) {
    client = make_session(TlsRole::Client, "B0000000");

    const Outcome outcome = run_handshake(*client, *server);
    EXPECT_EQ(outcome.server, -EPROTO);
    EXPECT_EQ(outcome.client, -EPROTO);
}

TEST_F(TlsSessionTest, RefusesToWriteBeforeTheHandshake) {
    EXPECT_EQ(client->write(bytes_of("early")), -EPROTO);
    EXPECT_TRUE(client->take_outgoing().empty());
}

TEST_F(TlsSessionTest, KeepsMessageBoundariesBothWays) {
    establish();

    ASSERT_EQ(client->write(bytes_of("one")), 0);
    ASSERT_EQ(client->write(bytes_of("three")), 0);
    server->receive(client->take_outgoing());

    std::array<std::uint8_t, 16> buffer{};
    EXPECT_EQ(server->read(buffer), 3);
    EXPECT_EQ(server->read(buffer), 5);
    EXPECT_EQ(std::string_view(reinterpret_cast<const char*>(buffer.data()), 5), "three");
    EXPECT_EQ(server->read(buffer), 0);

    ASSERT_EQ(server->write(bytes_of("reply")), 0);
    client->receive(server->take_outgoing());
    EXPECT_EQ(client->read(buffer), 5);
}

TEST_F(TlsSessionTest, HidesTheMessageOnTheWire) {
    establish();

    ASSERT_EQ(client->write(bytes_of("p4ssphrase")), 0);
    const auto wire = client->take_outgoing();

    const std::string_view text(reinterpret_cast<const char*>(wire.data()), wire.size());
    EXPECT_EQ(text.find("p4ssphrase"), std::string_view::npos);
}

TEST_F(TlsSessionTest, RejectsATamperedRecord) {
    establish();

    ASSERT_EQ(client->write(bytes_of("message")), 0);
    auto wire = client->take_outgoing();
    wire.back() ^= 0x01;
    server->receive(wire);

    std::array<std::uint8_t, 16> buffer{};
    EXPECT_EQ(server->read(buffer), -EPROTO);
}

TEST_F(TlsSessionTest, ReportsAMessageThatDoesNotFit) {
    establish();

    ASSERT_EQ(client->write(bytes_of("too long")), 0);
    server->receive(client->take_outgoing());

    std::array<std::uint8_t, 4> buffer{};
    EXPECT_EQ(server->read(buffer), -EMSGSIZE);
}

TEST_F(TlsSessionTest, StartsAFreshSessionAfterReconnecting) {
    establish();
    ASSERT_EQ(client->write(bytes_of("old")), 0);
    const auto old_record = client->take_outgoing();

    // A new connection: both sides start over with the same secret.
    client = make_session(TlsRole::Client);
    server = make_session(TlsRole::Server);
    establish();

    // A record from the previous session is not accepted in the new one.
    server->receive(old_record);
    std::array<std::uint8_t, 16> buffer{};
    EXPECT_EQ(server->read(buffer), -EPROTO);
}

} // namespace
