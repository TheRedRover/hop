#include "hop/security/tls_session.hpp"
#include "test_support.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <gtest/gtest.h>
#include <memory>
#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <string>
#include <string_view>

namespace {

using hop::security::DeviceKey;
using hop::security::TlsRole;
using hop::security::TlsSession;
using hop::test::bytes_of;
using hop::test::DEVICE_ID;
using hop::test::make_key;
using hop::test::OTHER_SECRET_HEX;
using hop::test::Outbox;
using hop::test::Packet;

std::unique_ptr<TlsSession> make_session(TlsRole role, Outbox& outbox,
                                         const DeviceKey& key = make_key()) {
    int error = 0;
    auto session = TlsSession::create(role, key, outbox, error);
    EXPECT_NE(session, nullptr) << error;
    return session;
}

/** A TLS 1.3 test server that offers a self-signed certificate without a PSK. */
class CertificateServer {
  public:
    /** Prepare a certificate-only server with in-memory TLS input and output. */
    CertificateServer() {
        EVP_PKEY* key = EVP_EC_gen("P-256");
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
        client.receive(reply);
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

TEST_F(TlsSessionTest, RejectsAServerThatSkipsThePsk) {
    CertificateServer impostor;

    int state = client->continue_handshake();
    for (int flight = 0; flight < 4 && state == 0; ++flight) {
        impostor.answer(client_outbox, *client);
        state = client->continue_handshake();
    }

    EXPECT_EQ(state, -EPROTO);
    EXPECT_EQ(client->send(bytes_of("p4ssphrase")), -EPROTO);
}

TEST_F(TlsSessionTest, SplitsPacketsToFitThePeer) {
    // The smallest MTU an LE L2CAP channel may have.
    constexpr std::size_t SMALLEST_MTU = 23;
    client_outbox.limit = SMALLEST_MTU;
    server_outbox.limit = SMALLEST_MTU;
    std::size_t largest = 0;
    const auto note_sizes = [&largest](const Outbox& outbox) {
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
    ASSERT_EQ(client->send(bytes_of(message)), 0);
    note_sizes(client_outbox);
    client_outbox.deliver_to(*server);

    std::array<std::uint8_t, 256> buffer{};
    EXPECT_EQ(server->read(buffer), 200);
    EXPECT_EQ(largest, SMALLEST_MTU);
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

TEST_F(TlsSessionTest, IgnoresTheFailureOfAnotherSession) {
    establish();
    ASSERT_EQ(client->send(bytes_of("one")), 0);
    client_outbox.deliver_to(*server);

    // Another pair of sessions on the same thread fails its handshake just before the read,
    // which leaves an error in OpenSSL's per-thread queue.
    Outbox stranger_outbox;
    Outbox device_outbox;
    auto stranger = make_session(TlsRole::Client, stranger_outbox, make_key("B0000000"));
    auto device = make_session(TlsRole::Server, device_outbox);
    ASSERT_EQ(stranger->continue_handshake(), 0);
    stranger_outbox.deliver_to(*device);
    ASSERT_EQ(device->continue_handshake(), -EPROTO);

    std::array<std::uint8_t, 16> buffer{};
    EXPECT_EQ(server->read(buffer), 3);
    EXPECT_EQ(server->read(buffer), 0);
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
