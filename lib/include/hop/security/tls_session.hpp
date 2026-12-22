#ifndef HOP_LIB_INCLUDE_HOP_SECURITY_TLS_SESSION_HPP
#define HOP_LIB_INCLUDE_HOP_SECURITY_TLS_SESSION_HPP

#include "hop/security/pre_shared_key.hpp"
#include "hop/transport/packet_sink.hpp"
#include <cstdint>
#include <memory>
#include <span>
#include <string>

// OpenSSL stays out of the public headers.
struct evp_md_st;
struct ssl_ctx_st;
struct ssl_session_st;
struct ssl_st;

namespace hop::security {

/** What both sides need for a session: the device ID and the key of that device. */
struct TlsCredentials {
    std::string device_id; ///< PSK identity, checked by the device.
    PreSharedKey psk;      ///< The shared key.
};

/** Which side of the handshake a session plays. */
enum class TlsRole { Client, Server };

/**
 * One TLS 1.3 session keyed by the pre-shared key, without certificates.
 *
 * Packets carry encrypted TLS bytes over the link: pass each one from the peer to
 * receive_packet(), and the session sends its own through the PacketSink, split to fit.
 * Messages are plain HOP messages: send_message() encrypts one into one TLS record, and
 * read_message() decrypts at most one record. Call continue_handshake() before either.
 */
class TlsSession {
  public:
    /**
     * Prepare a session for one device.
     *
     * @param role Select the client or server side of the handshake.
     * @param credentials The device ID and key. The session keeps its own copy.
     * @param peer Receives every packet the session sends. Must outlive the session.
     * @param error Set to a negative errno on failure.
     * @return The session, or nullptr if error is set.
     */
    [[nodiscard]]
    static std::unique_ptr<TlsSession> create(TlsRole role, const TlsCredentials& credentials,
                                              transport::PacketSink& peer, int& error);

    TlsSession(const TlsSession&)            = delete;
    TlsSession& operator=(const TlsSession&) = delete;

    /**
     * Queue a packet from the peer in the incoming buffer, which OpenSSL reads from.
     *
     * @param packet Encrypted TLS bytes as they arrived over the link.
     * @return 0, -EMSGSIZE if the packet exceeds INT_MAX bytes, or -ENOMEM if it could not be
     *         queued.
     */
    [[nodiscard]]
    int receive_packet(std::span<const std::uint8_t> packet);

    /**
     * Continue the handshake with the bytes received so far, and send its next flight or the
     * alert that ends it.
     *
     * @return 1 once established, 0 while waiting for the peer, -EPROTO if the handshake
     *         failed, for example with a different key, or the error of the sink.
     */
    [[nodiscard]]
    int continue_handshake();

    /**
     * Encrypt one provisioning message and send its TLS bytes through the packet sink.
     *
     * @param message One encoded HOP message, sent as one TLS record.
     * @return 0 on success, -EPROTO on TLS failure, or the error returned by the sink.
     */
    [[nodiscard]]
    int send_message(std::span<const std::uint8_t> message);

    /**
     * Decrypt the next message.
     *
     * @param buffer Receives the decrypted message.
     * @return The message length, 0 if no complete record has arrived, -EMSGSIZE if the message
     *         does not fit, -ECONNRESET if the peer closed the session, or -EPROTO before the
     *         handshake or for a record that fails authentication.
     */
    [[nodiscard]]
    int read_message(std::span<std::uint8_t> buffer);

    /**
     * Check that the session also agreed on an ephemeral key exchange, so a leaked pre-shared key
     * does not reveal recorded sessions.
     *
     * @return True if the established session has forward secrecy.
     */
    [[nodiscard]]
    bool has_forward_secrecy() const;

  private:
    /** Frees the SSL_CTX. */
    struct ContextFree {
        /** Release the OpenSSL context reference. */
        void operator()(ssl_ctx_st* context) const noexcept;
    };

    /** Frees the SSL object, its BIOs and its session keys. */
    struct SslFree {
        /** Release the session and its attached BIOs. */
        void operator()(ssl_st* ssl) const noexcept;
    };

    /** Copy the credentials and borrow the packet sink for this session. */
    TlsSession(const TlsCredentials& credentials, transport::PacketSink& peer);

    /** Return true once the handshake has finished with the pre-shared key. */
    [[nodiscard]]
    bool is_established() const;

    /** Send the TLS bytes OpenSSL has written to the outgoing buffer as packets to the peer. */
    [[nodiscard]]
    int send_packets();

    /**
     * While building the ClientHello, OpenSSL asks the client for a PSK identity and its key.
     * The client names the device ID and supplies the key of that device.
     */
    static int on_client_psk(ssl_st* ssl, const evp_md_st* digest, const unsigned char** identity,
                             std::size_t* identity_length, ssl_session_st** session);

    /**
     * OpenSSL asks the server for the key that belongs to the identity the client named.
     * The server has a key only for its own device ID.
     */
    static int on_server_psk(ssl_st* ssl, const unsigned char* identity,
                             std::size_t identity_length, ssl_session_st** session);

    TlsCredentials m_credentials;
    transport::PacketSink& m_peer;
    std::unique_ptr<ssl_ctx_st, ContextFree> m_context;
    std::unique_ptr<ssl_st, SslFree> m_ssl;
};

} // namespace hop::security

#endif // HOP_LIB_INCLUDE_HOP_SECURITY_TLS_SESSION_HPP
