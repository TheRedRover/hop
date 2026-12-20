#ifndef HOP_LIB_INCLUDE_HOP_SECURITY_TLS_SESSION_HPP
#define HOP_LIB_INCLUDE_HOP_SECURITY_TLS_SESSION_HPP

#include "hop/security/secret.hpp"
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// OpenSSL stays out of the public headers.
struct evp_md_st;
struct ssl_ctx_st;
struct ssl_session_st;
struct ssl_st;

namespace hop::security {

/** Which side of the handshake a session plays. */
enum class TlsRole { Client, Server };

/**
 * One TLS 1.3 session keyed by the setup secret, without certificates. It does no I/O.
 *
 * Pass every packet from the peer to receive(), then call handshake() or read(). After every
 * call, send take_outgoing() to the peer. Each write() becomes one TLS record, and each read()
 * returns one record, so message boundaries survive.
 */
class TlsSession {
  public:
    /**
     * Prepare a session for the device with this ID.
     *
     * @param device_id The PSK identity. The client offers it, the server accepts only it.
     * @param psk The setup secret. The session keeps its own copy.
     * @param error Set to a negative errno on failure.
     */
    [[nodiscard]]
    static std::unique_ptr<TlsSession> create(TlsRole role, std::string_view device_id,
                                              const Secret& psk, int& error);

    TlsSession(const TlsSession&) = delete;
    TlsSession& operator=(const TlsSession&) = delete;

    /** Queue bytes that arrived from the peer. */
    void receive(std::span<const std::uint8_t> bytes);

    /**
     * Continue the handshake with the bytes received so far.
     *
     * @return 1 once established, 0 while waiting for the peer, or -EPROTO if the handshake
     *         failed, for example with a different secret.
     */
    [[nodiscard]]
    int handshake();

    /** Take the bytes that must go to the peer, possibly none. */
    [[nodiscard]]
    std::vector<std::uint8_t> take_outgoing();

    /**
     * Encrypt one message as one record.
     *
     * @return 0, or -EPROTO if the session is not established or has failed.
     */
    [[nodiscard]]
    int write(std::span<const std::uint8_t> message);

    /**
     * Decrypt the next message.
     *
     * @return The message length, 0 if no complete record has arrived, -EMSGSIZE if the message
     *         does not fit, -ECONNRESET if the peer closed the session, or -EPROTO for a record
     *         that fails authentication.
     */
    [[nodiscard]]
    int read(std::span<std::uint8_t> buffer);

    /**
     * Check that the handshake used an ephemeral (EC)DHE key exchange, so a leaked setup secret
     * does not reveal earlier sessions.
     */
    [[nodiscard]]
    bool has_forward_secrecy() const;

  private:
    /** Frees the SSL_CTX. */
    struct ContextFree {
        void operator()(ssl_ctx_st* context) const noexcept;
    };

    /** Frees the SSL object, its BIOs and its session keys. */
    struct SslFree {
        void operator()(ssl_st* ssl) const noexcept;
    };

    TlsSession(std::string_view device_id, const Secret& psk);

    /** OpenSSL asks the client which PSK to offer. */
    static int on_client_psk(ssl_st* ssl, const evp_md_st* digest, const unsigned char** identity,
                             std::size_t* identity_length, ssl_session_st** session);
    /** OpenSSL asks the server for the PSK of the identity the client offered. */
    static int on_server_psk(ssl_st* ssl, const unsigned char* identity,
                             std::size_t identity_length, ssl_session_st** session);

    std::string m_device_id;
    Secret m_psk;
    std::unique_ptr<ssl_ctx_st, ContextFree> m_context;
    std::unique_ptr<ssl_st, SslFree> m_ssl;
};

} // namespace hop::security

#endif // HOP_LIB_INCLUDE_HOP_SECURITY_TLS_SESSION_HPP
