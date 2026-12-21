#ifndef HOP_DAEMON_SRC_BLE_CONNECTION_HPP
#define HOP_DAEMON_SRC_BLE_CONNECTION_HPP

#include "event/registration.hpp"
#include "hop/security/device_key.hpp"
#include "hop/security/tls_session.hpp"
#include "hop/transport/packet_sink.hpp"
#include "provisioning/request_handler.hpp"
#include "provisioning/session.hpp"
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <systemd/sd-event.h>
#include <vector>

namespace hop::daemon::ble {

/** Time limits of a configurator connection. Tests shorten them. */
struct ConnectionTimeouts {
    /** Longest time from accepting the connection to a finished handshake. */
    std::chrono::microseconds handshake = std::chrono::seconds(10);
    /** Idle limit after authentication. The default allows time for the Wi-Fi attempt. */
    std::chrono::microseconds idle = std::chrono::seconds(90);
};

/**
 * One configurator session over a TLS-protected packet socket.
 *
 * After authentication, each TLS record carries one provisioning request or reply.
 * Closing the socket cancels the timer. The object can still receive late replies,
 * which it drops.
 */
class Connection final : public provisioning::Session,
                         public hop::transport::PacketSink,
                         public std::enable_shared_from_this<Connection> {
  public:
    /**
     * Take a connected socket and schedule asynchronous TLS handshake processing.
     *
     * @param event Borrowed loop for socket input and deadlines.
     * @param fd Connected SOCK_SEQPACKET descriptor transferred to the connection.
     * @param receive_mtu The largest packet the peer may send.
     * @param send_mtu The largest packet the peer accepts. Longer TLS flights are split.
     * @param key The device ID and setup secret that every configurator must prove.
     * @param handler Receives authenticated requests and must outlive the connection.
     * @param error Receives a negative errno on failure, in which case fd is closed.
     * @param timeouts Handshake and idle limits.
     * @return The connection, or nullptr on error.
     */
    [[nodiscard]]
    static std::shared_ptr<Connection> create(sd_event* event, int fd, std::size_t receive_mtu,
                                              std::size_t send_mtu, const security::DeviceKey& key,
                                              provisioning::RequestHandler& handler, int& error,
                                              ConnectionTimeouts timeouts = {});

    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    /** Release the socket watch and timer even if the peer is still connected. */
    ~Connection() override = default;

    /**
     * Send on an authenticated socket and reschedule its idle timeout. Drop replies after closure.
     */
    void send(hop::provisioning::Reply reply) override;

    /** Return true while the socket watch is active, including during the TLS handshake. */
    [[nodiscard]]
    bool is_open() const noexcept;

  private:
    /** Size the receive buffer to detect a packet that exceeds the negotiated MTU. */
    Connection(provisioning::RequestHandler& handler, std::size_t receive_mtu, std::size_t send_mtu,
               ConnectionTimeouts timeouts);

    /** Process TLS input and reschedule the asynchronous idle timeout after authentication. */
    void on_readable(int fd);

    /** Decrypt every complete message and pass each request to the handler. */
    void read_messages();

    /** Send a packet without blocking and renew the idle timeout after authentication. */
    [[nodiscard]]
    int send_packet(std::span<const std::uint8_t> packet) override;

    /** The send MTU, so that TLS splits its flights to fit it. */
    [[nodiscard]]
    std::size_t max_packet_size() const override;

    /** Reschedule the asynchronous idle timeout after an authenticated packet. */
    void restart_idle_timer_async();

    /** Close the connection when the handshake or idle deadline expires. */
    void on_timeout();

    /** Dispatch requests, including Configure which may start Wi-Fi asynchronously. */
    void dispatch(const hop::provisioning::Request& request);

    /** Close the socket and stop the timer. Later replies are dropped. */
    void close();

    provisioning::RequestHandler& m_handler;

    /** TLS sends its encrypted packets through this connection. */
    std::unique_ptr<security::TlsSession> m_tls;

    /** Set once the handshake has proven that the peer holds the setup secret. */
    bool m_authenticated = false;
    ConnectionTimeouts m_timeouts;

    /** Owns the socket, or is null once the connection is closed. */
    event::Source m_source;

    /** Runs the handshake timeout, then the idle timeout. Null once the connection is closed. */
    event::Source m_timer;

    /** One byte longer than the MTU, so a longer packet shows up as an overflow. */
    std::vector<std::uint8_t> m_buffer;
    std::size_t m_send_mtu;
};

} // namespace hop::daemon::ble

#endif // HOP_DAEMON_SRC_BLE_CONNECTION_HPP
