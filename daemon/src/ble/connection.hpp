#ifndef HOP_DAEMON_SRC_BLE_CONNECTION_HPP
#define HOP_DAEMON_SRC_BLE_CONNECTION_HPP

#include "ble/send_buffer.hpp"
#include "hop/provisioning/messages.hpp"
#include "hop/security/tls_session.hpp"
#include "hop/systemd/handle.hpp"
#include "hop/transport/ble/l2cap.hpp"
#include "hop/transport/packet_sink.hpp"
#include "provisioning/request_handler.hpp"
#include "provisioning/session.hpp"
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <systemd/sd-event.h>
#include <vector>

namespace hop::daemon::ble {

/**
 * Time limits of a configurator connection. Tests shorten them. The idle limit covers a whole
 * Wi-Fi attempt, during which the configurator may stay silent.
 */
struct ConnectionTimeouts {
    std::chrono::microseconds handshake = std::chrono::seconds(10); ///< Accept to handshake end.
    std::chrono::microseconds idle      = std::chrono::seconds(90); ///< Silence after it.
    std::chrono::microseconds alert     = std::chrono::seconds(2);  ///< Grace after a TLS alert.
};

/**
 * One configurator connection: a TLS session over a connected L2CAP socket.
 *
 * Once the handshake proves the key, each TLS record carries one request or one reply. The
 * connection passes requests to the handler with itself as the session.
 */
class Connection final : public provisioning::Session,
                         public hop::transport::PacketSink,
                         public std::enable_shared_from_this<Connection> {
  public:
    /**
     * Take a connected socket and wait for the configurator's handshake on the event loop.
     *
     * @param event The loop that runs the socket and the deadlines.
     * @param fd The connected SOCK_SEQPACKET socket. The connection owns it, even on failure.
     * @param mtu The largest packets the socket sends and receives.
     * @param credentials The device ID and key that the configurator must prove.
     * @param handler Receives the requests. It must outlive the connection.
     * @param error Receives a negative errno-style value on failure.
     * @param timeouts Time limits of the connection.
     * @return The connection, or nullptr if error is set.
     */
    [[nodiscard]]
    static std::shared_ptr<Connection> create(sd_event* event, int fd, hop::transport::ble::Mtu mtu,
                                              const hop::security::TlsCredentials& credentials,
                                              provisioning::RequestHandler& handler, int& error,
                                              ConnectionTimeouts timeouts = {});

    Connection(const Connection&)            = delete;
    Connection& operator=(const Connection&) = delete;

    /** Close the socket and stop the deadline, even if the peer is still connected. */
    ~Connection() override = default;

    /** Encrypt and send a reply, or drop it unless the session is authenticated. */
    void send(const hop::provisioning::Reply& reply) override;

    /** Return true until the socket is closed, including while the handshake runs. */
    [[nodiscard]]
    bool is_open() const noexcept;

  private:
    /** Where the connection is in its life. */
    enum class Phase {
        Handshake,     ///< Waiting for the configurator to prove the key.
        Authenticated, ///< Carrying requests and replies.
        Closing,       ///< TLS failed and sent an alert. Waiting for the peer to hang up.
        Closed,        ///< The socket is closed. Replies are dropped.
    };

    /** Keep the handler and size the receive buffer. */
    Connection(provisioning::RequestHandler& handler, hop::transport::ble::Mtu mtu,
               ConnectionTimeouts timeouts);

    /** Send the bytes that wait once the socket has room, then handle input or a hangup. */
    void on_io(int fd, std::uint32_t events);

    /** Receive one packet and pass it to TLS, or notice that the peer hung up. */
    void on_readable(int fd);

    /** Advance the handshake with the packets received so far. */
    void continue_handshake();

    /** Decrypt every complete record and pass each request to the handler. */
    void read_requests();

    /** Pass one request to the handler, with this connection as the session. */
    void dispatch(const hop::provisioning::Request& request);

    /**
     * Send one TLS packet without blocking, or keep it until the socket has room. TLS calls this
     * for every packet it writes.
     */
    [[nodiscard]]
    int send_packet(std::span<const std::uint8_t> packet) override;

    /** Send as many of the waiting bytes as the socket takes, and watch for room for the rest. */
    [[nodiscard]]
    int send_pending();

    /** The configurator's receive MTU, so TLS splits its records to fit. */
    [[nodiscard]]
    std::size_t max_packet_size() const override;

    /** Move the idle deadline after traffic of an authenticated session. */
    void restart_idle_timer();

    /** Close when the deadline of the current phase expires. */
    void on_timeout();

    /** Keep the socket a little longer, so the TLS alert reaches the peer before it closes. */
    void close_after_alert();

    /** Close the socket and stop the deadline. */
    void close();

    provisioning::RequestHandler& m_handler;
    ConnectionTimeouts m_timeouts;
    Phase m_phase = Phase::Handshake;

    // One byte longer than the receive MTU, so a longer packet shows up as a full buffer.
    std::vector<std::uint8_t> m_buffer;
    std::size_t m_send_mtu;

    // Bytes that the socket had no room for yet.
    SendBuffer m_pending;

    // A fresh session per connection, so nothing carries over from the last configurator.
    std::unique_ptr<hop::security::TlsSession> m_tls;

    // The deadline of the current phase: handshake, idle or alert.
    systemd::EventSource m_timer;

    // Owns the socket. Empty once the connection is closed.
    systemd::EventSource m_socket;
};

} // namespace hop::daemon::ble

#endif // HOP_DAEMON_SRC_BLE_CONNECTION_HPP
