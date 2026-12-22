#include "hop/security/tls_session.hpp"
#include <algorithm>
#include <cerrno>
#include <climits>
#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <vector>

namespace hop::security {

namespace {

// TLS_AES_128_GCM_SHA256, the only cipher suite the session allows.
constexpr unsigned char CIPHER_ID[] = {0x13, 0x01};

/** Frees a BIO that no SSL object owns yet. */
struct BioFree {
    /** Release a BIO before ownership passes to SSL. */
    void operator()(BIO* bio) const noexcept {
        BIO_free(bio);
    }
};

/** Frees an SSL_SESSION that has not been handed to OpenSSL yet. */
struct SessionFree {
    /** Drop the local session reference. */
    void operator()(SSL_SESSION* session) const noexcept {
        SSL_SESSION_free(session);
    }
};

using BioPtr     = std::unique_ptr<BIO, BioFree>;
using SessionPtr = std::unique_ptr<SSL_SESSION, SessionFree>;

/** A memory BIO that reports "try again" rather than end of file when it is empty. */
BioPtr new_memory_bio() {
    BioPtr bio(BIO_new(BIO_s_mem()));
    if (bio) {
        BIO_set_mem_eof_return(bio.get(), -1);
    }

    return bio;
}

/** Build the resumption-style session that carries the external PSK. */
SessionPtr new_psk_session(SSL* ssl, std::span<const std::uint8_t> psk) {
    const SSL_CIPHER* cipher = SSL_CIPHER_find(ssl, CIPHER_ID);
    SessionPtr session(SSL_SESSION_new());
    if (!cipher || !session ||
        SSL_SESSION_set1_master_key(session.get(), psk.data(), psk.size()) != 1 ||
        SSL_SESSION_set_cipher(session.get(), cipher) != 1 ||
        SSL_SESSION_set_protocol_version(session.get(), TLS1_3_VERSION) != 1) {
        return nullptr;
    }

    return session;
}

/**
 * Drop errors that earlier OpenSSL calls on this thread left behind, for example from another
 * session. SSL_get_error() would otherwise report one of them as a failure of the next call.
 */
void clear_stale_errors() {
    ERR_clear_error();
}

} // namespace

std::unique_ptr<TlsSession> TlsSession::create(TlsRole role, const TlsCredentials& credentials,
                                               transport::PacketSink& peer, int& error) {
    std::unique_ptr<TlsSession> session(new TlsSession(credentials, peer));
    const bool client = role == TlsRole::Client;

    session->m_context.reset(SSL_CTX_new(client ? TLS_client_method() : TLS_server_method()));
    SSL_CTX* context = session->m_context.get();
    // TLS 1.3 only, one cipher suite, no tickets and so no resumption or 0-RTT. Without
    // SSL_OP_ALLOW_NO_DHE_KEX, OpenSSL accepts the PSK only together with (EC)DHE.
    if (!context || SSL_CTX_set_min_proto_version(context, TLS1_3_VERSION) != 1 ||
        SSL_CTX_set_max_proto_version(context, TLS1_3_VERSION) != 1 ||
        SSL_CTX_set_ciphersuites(context, "TLS_AES_128_GCM_SHA256") != 1 ||
        SSL_CTX_set_num_tickets(context, 0) != 1) {
        error = -ENOMEM;
        return nullptr;
    }

    // OpenSSL also wipes its own copy of each decrypted record, which may hold a passphrase.
    SSL_CTX_set_options(context, SSL_OP_NO_TICKET | SSL_OP_CLEANSE_PLAINTEXT);
    if (client) {
        // The server may skip the PSK and send a certificate instead. With no trusted
        // certificates loaded, the client rejects every one of them.
        SSL_CTX_set_verify(context, SSL_VERIFY_PEER, nullptr);
        SSL_CTX_set_psk_use_session_callback(context, on_client_psk);
    } else {
        SSL_CTX_set_psk_find_session_callback(context, on_server_psk);
    }

    session->m_ssl.reset(SSL_new(context));
    BioPtr incoming = new_memory_bio();
    BioPtr outgoing = new_memory_bio();
    if (!session->m_ssl || !incoming || !outgoing) {
        error = -ENOMEM;
        return nullptr;
    }

    SSL* ssl = session->m_ssl.get();
    // SSL_set_bio takes ownership of both BIOs.
    SSL_set_bio(ssl, incoming.release(), outgoing.release());
    SSL_set_app_data(ssl, session.get());
    if (client) {
        SSL_set_connect_state(ssl);
    } else {
        SSL_set_accept_state(ssl);
    }

    error = 0;
    return session;
}

TlsSession::TlsSession(const TlsCredentials& credentials, transport::PacketSink& peer)
    : m_credentials(credentials), m_peer(peer) {}

void TlsSession::ContextFree::operator()(SSL_CTX* context) const noexcept {
    SSL_CTX_free(context);
}

void TlsSession::SslFree::operator()(SSL* ssl) const noexcept {
    // This also frees the BIOs and wipes the session keys.
    SSL_free(ssl);
}

int TlsSession::receive_packet(std::span<const std::uint8_t> packet) {
    // BIO_write takes an int length.
    if (packet.size() > INT_MAX) {
        return -EMSGSIZE;
    }

    // The memory buffer grows as needed, so a short write means that allocation failed.
    BIO* incoming     = SSL_get_rbio(m_ssl.get());
    const int written = BIO_write(incoming, packet.data(), static_cast<int>(packet.size()));
    if (written != static_cast<int>(packet.size())) {
        return -ENOMEM;
    }

    return 0;
}

int TlsSession::continue_handshake() {
    clear_stale_errors();
    const int result = SSL_do_handshake(m_ssl.get());

    int state = -EPROTO;
    if (result == 1 && is_established()) {
        state = 1;
    } else if (SSL_get_error(m_ssl.get(), result) == SSL_ERROR_WANT_READ) {
        state = 0;
    }

    // Send the next flight, or the alert that tells the peer why the handshake failed.
    const int sent = send_packets();

    // A failed handshake matters more than a failed alert.
    if (state < 0) {
        return state;
    }

    if (sent < 0) {
        return sent;
    }

    return state;
}

int TlsSession::send_message(std::span<const std::uint8_t> message) {
    if (!is_established() || message.size() > INT_MAX) {
        return -EPROTO;
    }

    // HOP limits each message to one record. Require OpenSSL to accept all bytes in one call.
    clear_stale_errors();
    const int written = SSL_write(m_ssl.get(), message.data(), static_cast<int>(message.size()));
    if (written != static_cast<int>(message.size())) {
        return -EPROTO;
    }

    return send_packets();
}

int TlsSession::read_message(std::span<std::uint8_t> buffer) {
    // SSL_read would otherwise continue the handshake itself and leave its reply unsent.
    if (!is_established()) {
        return -EPROTO;
    }

    clear_stale_errors();
    const int length = SSL_read(m_ssl.get(), buffer.data(), static_cast<int>(buffer.size()));
    if (length > 0) {
        // SSL_read returns at most one record. Bytes left in it mean the message was cut.
        return SSL_pending(m_ssl.get()) > 0 ? -EMSGSIZE : length;
    }

    switch (SSL_get_error(m_ssl.get(), length)) {
        case SSL_ERROR_WANT_READ:
            return 0;
        case SSL_ERROR_ZERO_RETURN:
            return -ECONNRESET;
        default:
            // Tell the peer why with the alert OpenSSL queued. The session is over anyway, so a
            // failure to send it changes nothing.
            static_cast<void>(send_packets());
            return -EPROTO;
    }
}

int TlsSession::send_packets() {
    BIO* outgoing = SSL_get_wbio(m_ssl.get());
    std::vector<std::uint8_t> bytes(BIO_ctrl_pending(outgoing));
    if (bytes.empty()) {
        return 0;
    }

    BIO_read(outgoing, bytes.data(), static_cast<int>(bytes.size()));

    // TLS is a byte stream, so the peer can take a flight in pieces as small as its link needs.
    const std::size_t limit = std::max<std::size_t>(m_peer.max_packet_size(), 1);
    const std::span<const std::uint8_t> all(bytes);
    for (std::size_t offset = 0; offset < all.size(); offset += limit) {
        const int error =
            m_peer.send_packet(all.subspan(offset, std::min(limit, all.size() - offset)));
        if (error < 0) {
            return error;
        }
    }

    return 0;
}

bool TlsSession::has_forward_secrecy() const {
    return is_established() && SSL_get_negotiated_group(m_ssl.get()) != 0;
}

bool TlsSession::is_established() const {
    // A server may finish a certificate handshake instead, which proves nothing about the key.
    return SSL_is_init_finished(m_ssl.get()) && SSL_session_reused(m_ssl.get()) == 1;
}

int TlsSession::on_client_psk(SSL* ssl, const EVP_MD* digest, const unsigned char** identity,
                              std::size_t* identity_length, SSL_SESSION** session) {
    const auto* self         = static_cast<const TlsSession*>(SSL_get_app_data(ssl));
    const SSL_CIPHER* cipher = SSL_CIPHER_find(ssl, CIPHER_ID);
    *session                 = nullptr;
    // After a HelloRetryRequest OpenSSL asks again with the digest it settled on.
    if (!cipher || (digest && digest != SSL_CIPHER_get_handshake_digest(cipher))) {
        return 1;
    }

    // OpenSSL takes ownership of the session.
    const std::string& device_id = self->m_credentials.device_id;
    *session                     = new_psk_session(ssl, self->m_credentials.psk.bytes()).release();
    *identity                    = reinterpret_cast<const unsigned char*>(device_id.data());
    *identity_length             = device_id.size();
    return *session ? 1 : 0;
}

int TlsSession::on_server_psk(SSL* ssl, const unsigned char* identity, std::size_t identity_length,
                              SSL_SESSION** session) {
    const auto* self = static_cast<const TlsSession*>(SSL_get_app_data(ssl));
    const std::string_view offered(reinterpret_cast<const char*>(identity), identity_length);
    *session = nullptr;
    // Another device ID gets no PSK, and without a certificate the handshake then fails.
    if (offered != self->m_credentials.device_id) {
        return 1;
    }

    // OpenSSL takes ownership of the session.
    *session = new_psk_session(ssl, self->m_credentials.psk.bytes()).release();
    return *session ? 1 : 0;
}

} // namespace hop::security
