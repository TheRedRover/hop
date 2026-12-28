#include "hop/security/tls_session.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <deque>
#include <gtest/gtest.h>
#include <limits>
#include <memory>
#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <string>
#include <string_view>
#include <vector>

namespace {

using hop::security::PreSharedKey;
using hop::security::TlsCredentials;
using hop::security::TlsRole;
using hop::security::TlsSession;

using Packet = std::vector<std::uint8_t>;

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

/** Collects the packets a TLS session sends, in order. */
class Outbox final : public hop::transport::PacketSink {
  public:
    /** Copy the packet into the queue for later delivery. */
    int send_packet(std::span<const std::uint8_t> packet) override {
        if (send_error != 0) {
            return send_error;
        }
        packets.emplace_back(packet.begin(), packet.end());
        return 0;
    }

    /** Return the packet limit chosen for this test. */
    [[nodiscard]]
    std::size_t max_packet_size() const override {
        return limit;
    }

    /** Hand every collected packet to another session. */
    void deliver_to(TlsSession& peer) {
        for (const Packet& packet : packets) {
            EXPECT_EQ(peer.receive_packet(packet), 0);
        }

        packets.clear();
    }

    int send_error = 0;         ///< Negative errno to return instead of sending.
    std::deque<Packet> packets; ///< Sent packets, in order.
    std::size_t limit = std::numeric_limits<std::size_t>::max(); ///< Peer packet limit.
};

std::unique_ptr<TlsSession> make_session(TlsRole role, Outbox& outbox,
                                         const TlsCredentials& credentials = make_credentials()) {
    int error    = 0;
    auto session = TlsSession::create(role, credentials, outbox, error);
    EXPECT_NE(session, nullptr) << error;
    return session;
}

/** A TLS 1.3 test server that offers a self-signed certificate without a PSK. */
class CertificateServer {
  public:
    /** Prepare a certificate-only server with in-memory TLS input and output. */
    CertificateServer() {
        EVP_PKEY* key     = EVP_EC_gen("P-256");
        X509* certificate = X509_new();
        X509_gmtime_adj(X509_getm_notBefore(certificate), 0);
        X509_gmtime_adj(X509_getm_notAfter(certificate), 3600);
        X509_set_pubkey(certificate, key);
        X509_set_issuer_name(certificate, X509_get_subject_name(certificate));
        X509_sign(certificate, key, EVP_sha256());

        SSL_CTX_use_certificate(m_context.get(), certificate);
        SSL_CTX_use_PrivateKey(m_context.get(), key);
        X509_free(certificate);
        EVP_PKEY_free(key);

        // The SSL object copies the certificate from the context, so it comes last.
        m_ssl.reset(SSL_new(m_context.get()));
        BIO* incoming = BIO_new(BIO_s_mem());
        BIO_set_mem_eof_return(incoming, -1);
        SSL_set_bio(m_ssl.get(), incoming, BIO_new(BIO_s_mem()));
        SSL_set_accept_state(m_ssl.get());
    }

    /** Take the packets the client sent and pass the answer back to it. */
    void answer(Outbox& from_client, TlsSession& client) {
        for (const Packet& packet : from_client.packets) {
            BIO_write(SSL_get_rbio(m_ssl.get()), packet.data(), static_cast<int>(packet.size()));
        }

        from_client.packets.clear();
        SSL_do_handshake(m_ssl.get());

        BIO* outgoing = SSL_get_wbio(m_ssl.get());
        Packet reply(BIO_ctrl_pending(outgoing));
        BIO_read(outgoing, reply.data(), static_cast<int>(reply.size()));
        EXPECT_EQ(client.receive_packet(reply), 0);
    }

  private:
    std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> m_context{SSL_CTX_new(TLS_server_method()),
                                                                SSL_CTX_free};
    std::unique_ptr<SSL, decltype(&SSL_free)> m_ssl{nullptr, SSL_free};
};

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

    /** Run the handshake and require both sides to finish it. */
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

/** Both sides finish with the same key, and the PSK still comes with an ECDHE key exchange. */
TEST_F(TlsSessionTest, CompletesTheHandshakeWithTheSameKey) {
    establish();

    EXPECT_TRUE(client->has_forward_secrecy());
    EXPECT_TRUE(server->has_forward_secrecy());
}

/** A key that differs in one bit fails the handshake on both sides. */
TEST_F(TlsSessionTest, FailsWithAnotherKey) {
    server =
        make_session(TlsRole::Server, server_outbox, make_credentials(DEVICE_ID, OTHER_KEY_HEX));

    const Outcome outcome = run_handshake();
    EXPECT_EQ(outcome.server, -EPROTO);
    EXPECT_EQ(outcome.client, -EPROTO);
}

/** The device has no key for another device ID, so the handshake fails. */
TEST_F(TlsSessionTest, FailsForAnotherDevice) {
    client = make_session(TlsRole::Client, client_outbox, make_credentials("B0000000"));

    const Outcome outcome = run_handshake();
    EXPECT_EQ(outcome.server, -EPROTO);
    EXPECT_EQ(outcome.client, -EPROTO);
}

/** A server that answers with a certificate instead of the PSK gets nothing from the client. */
TEST_F(TlsSessionTest, RejectsAServerThatSkipsThePsk) {
    CertificateServer impostor;

    int state = client->continue_handshake();
    for (int flight = 0; flight < 4 && state == 0; ++flight) {
        impostor.answer(client_outbox, *client);
        state = client->continue_handshake();
    }

    EXPECT_EQ(state, -EPROTO);
    EXPECT_EQ(client->send_message(bytes_of("p4ssphrase")), -EPROTO);
}

/** Every packet fits the smallest MTU of an LE L2CAP channel, during and after the handshake. */
TEST_F(TlsSessionTest, SplitsPacketsToFitThePeer) {
    // The smallest MTU an LE L2CAP channel may have.
    constexpr std::size_t SMALLEST_MTU = 23;
    client_outbox.limit                = SMALLEST_MTU;
    server_outbox.limit                = SMALLEST_MTU;
    std::size_t largest                = 0;
    const auto note_sizes              = [&largest](const Outbox& outbox) {
        for (const Packet& packet : outbox.packets) {
            largest = std::max(largest, packet.size());
        }
    };

    Outcome outcome{client->continue_handshake(), 0};
    for (int flight = 0; flight < 4 && (outcome.client != 1 || outcome.server != 1); ++flight) {
        note_sizes(client_outbox);
        client_outbox.deliver_to(*server);
        outcome.server = server->continue_handshake();
        note_sizes(server_outbox);
        server_outbox.deliver_to(*client);
        outcome.client = client->continue_handshake();
    }

    ASSERT_EQ(outcome.client, 1);
    ASSERT_EQ(outcome.server, 1);

    const std::string message(200, 'm');
    ASSERT_EQ(client->send_message(bytes_of(message)), 0);
    note_sizes(client_outbox);
    client_outbox.deliver_to(*server);

    std::array<std::uint8_t, 256> buffer{};
    EXPECT_EQ(server->read_message(buffer), 200);
    EXPECT_EQ(largest, SMALLEST_MTU);
}

/** Nothing leaves the session unencrypted. */
TEST_F(TlsSessionTest, RefusesToSendBeforeTheHandshake) {
    EXPECT_EQ(client->send_message(bytes_of("early")), -EPROTO);
    EXPECT_TRUE(client_outbox.packets.empty());
}

/** Reading before the handshake fails and leaves the handshake to continue_handshake(). */
TEST_F(TlsSessionTest, RefusesToReadBeforeTheHandshake) {
    ASSERT_EQ(client->continue_handshake(), 0);
    client_outbox.deliver_to(*server);

    std::array<std::uint8_t, 16> buffer{};
    EXPECT_EQ(server->read_message(buffer), -EPROTO);
    EXPECT_TRUE(server_outbox.packets.empty());

    // The ClientHello is still queued, so the handshake completes as usual.
    establish();
}

/** Each read returns exactly one message, in order, in both directions. */
TEST_F(TlsSessionTest, KeepsMessageBoundariesBothWays) {
    establish();

    ASSERT_EQ(client->send_message(bytes_of("one")), 0);
    ASSERT_EQ(client->send_message(bytes_of("three")), 0);
    client_outbox.deliver_to(*server);

    std::array<std::uint8_t, 16> buffer{};
    EXPECT_EQ(server->read_message(buffer), 3);
    EXPECT_EQ(server->read_message(buffer), 5);
    EXPECT_EQ(std::string_view(reinterpret_cast<const char*>(buffer.data()), 5), "three");
    EXPECT_EQ(server->read_message(buffer), 0);

    ASSERT_EQ(server->send_message(bytes_of("reply")), 0);
    server_outbox.deliver_to(*client);
    EXPECT_EQ(client->read_message(buffer), 5);
}

/** The plaintext does not appear in the bytes that are sent. */
TEST_F(TlsSessionTest, HidesTheMessageOnTheWire) {
    establish();

    ASSERT_EQ(client->send_message(bytes_of("p4ssphrase")), 0);

    ASSERT_EQ(client_outbox.packets.size(), 1U);
    const Packet& wire = client_outbox.packets[0];
    const std::string_view text(reinterpret_cast<const char*>(wire.data()), wire.size());
    EXPECT_EQ(text.find("p4ssphrase"), std::string_view::npos);
}

/** A record with one flipped bit fails authentication. */
TEST_F(TlsSessionTest, RejectsATamperedRecord) {
    establish();

    ASSERT_EQ(client->send_message(bytes_of("message")), 0);
    client_outbox.packets.back().back() ^= 0x01;
    client_outbox.deliver_to(*server);

    std::array<std::uint8_t, 16> buffer{};
    EXPECT_EQ(server->read_message(buffer), -EPROTO);
}

/** A message longer than the buffer is an error, not a cut message. */
TEST_F(TlsSessionTest, ReportsAMessageThatDoesNotFit) {
    establish();

    ASSERT_EQ(client->send_message(bytes_of("too long")), 0);
    client_outbox.deliver_to(*server);

    std::array<std::uint8_t, 4> buffer{};
    EXPECT_EQ(server->read_message(buffer), -EMSGSIZE);
}

/** An error that another session left in OpenSSL's thread queue does not fail this one. */
TEST_F(TlsSessionTest, IgnoresTheFailureOfAnotherSession) {
    establish();
    ASSERT_EQ(client->send_message(bytes_of("one")), 0);
    client_outbox.deliver_to(*server);

    // Another pair of sessions on the same thread fails its handshake just before the read,
    // which leaves an error in OpenSSL's per-thread queue.
    Outbox stranger_outbox;
    Outbox device_outbox;
    auto stranger = make_session(TlsRole::Client, stranger_outbox, make_credentials("B0000000"));
    auto device   = make_session(TlsRole::Server, device_outbox);
    ASSERT_EQ(stranger->continue_handshake(), 0);
    stranger_outbox.deliver_to(*device);
    ASSERT_EQ(device->continue_handshake(), -EPROTO);

    std::array<std::uint8_t, 16> buffer{};
    EXPECT_EQ(server->read_message(buffer), 3);
    EXPECT_EQ(server->read_message(buffer), 0);
}

/** A record from an earlier session cannot be replayed into a new one. */
TEST_F(TlsSessionTest, StartsAFreshSessionAfterReconnecting) {
    establish();
    ASSERT_EQ(client->send_message(bytes_of("old")), 0);
    const Packet old_record = client_outbox.packets.back();
    client_outbox.packets.clear();

    // A new connection: both sides start over with the same key.
    client = make_session(TlsRole::Client, client_outbox);
    server = make_session(TlsRole::Server, server_outbox);
    establish();

    // A record from the previous session is not accepted in the new one.
    EXPECT_EQ(server->receive_packet(old_record), 0);
    std::array<std::uint8_t, 16> buffer{};
    EXPECT_EQ(server->read_message(buffer), -EPROTO);
}

/** Preserve the link error so the caller can distinguish it from a rejected handshake. */
TEST_F(TlsSessionTest, ReportsALinkFailureDuringTheHandshake) {
    client_outbox.send_error = -ECONNRESET;
    EXPECT_EQ(client->continue_handshake(), -ECONNRESET);
    EXPECT_TRUE(client_outbox.packets.empty());
}

/** Once connected, the sender must still report a failed write to the channel. */
TEST_F(TlsSessionTest, ReportsALinkFailureAfterTheHandshake) {
    establish();
    server_outbox.send_error = -EPIPE;
    EXPECT_EQ(server->send_message(bytes_of("reply")), -EPIPE);
    EXPECT_TRUE(server_outbox.packets.empty());
}

} // namespace
