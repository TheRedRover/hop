#ifndef HOP_DAEMON_SRC_BLE_CONNECTION_HPP
#define HOP_DAEMON_SRC_BLE_CONNECTION_HPP

#include "hop/security/device_key.hpp"
#include "hop/security/tls_session.hpp"
#include "hop/transport/packet_sink.hpp"
#include "provisioning/request_handler.hpp"
#include "provisioning/session.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <systemd/sd-event.h>
#include <vector>

namespace hop::daemon::ble {

/**
 * One configurator connection on a packet socket, protected by TLS.
 *
 * The packets carry a TLS session. Only after its handshake does the connection decrypt
 * provisioning messages, one per TLS record. Requests go to the handler together with this
 * connection, which then carries the encrypted replies. The connection closes its socket when
 * the handshake fails, the peer leaves, sends something that is not a request, or stops reading
 * replies. The object stays alive after that and drops later replies, so the owner decides when
 * to release it.
 */
class Connection final : public provisioning::Session,
                         public hop::transport::PacketSink,
                         public std::enable_shared_from_this<Connection> {
  public:
    /**
     * Take a connected SOCK_SEQPACKET socket and watch it on the event loop.
     *
     * @param mtu The largest packet the peer may send.
     * @param key The device ID and setup secret that every configurator must prove.
     * @param error Receives a negative errno value on failure. fd is closed then.
     * @return The connection, or nullptr on error.
     */
    [[nodiscard]]
    static std::shared_ptr<Connection> create(sd_event* event, int fd, std::size_t mtu,
                                              const security::DeviceKey& key,
                                              provisioning::RequestHandler& handler, int& error);

    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;
    ~Connection() override;

    /** Encode, encrypt and send a reply. Closes the connection if it cannot be sent. */
    void send(hop::provisioning::Message reply) override;

    /** Check whether the socket is still open. */
    [[nodiscard]]
    bool is_open() const noexcept;

  private:
    Connection(provisioning::RequestHandler& handler, std::size_t mtu);

    /** The event loop reports a packet: pass it to TLS, then to the handshake or the reader. */
    void on_readable(int fd);

    /** Decrypt every complete message and pass each request to the handler. */
    void read_messages();

    /** TLS sends a packet to the configurator. Closes the connection if it cannot be sent. */
    [[nodiscard]]
    int send_packet(std::span<const std::uint8_t> packet) override;

    /** Pass a request to the handler, or close the connection for any other message. */
    void dispatch(hop::provisioning::Message message);

    /** Close the socket. Later replies are dropped. */
    void close();

    provisioning::RequestHandler& m_handler;
    /** Sends through this connection. */
    std::unique_ptr<security::TlsSession> m_tls;
    /** Set once the handshake has proven that the peer holds the setup secret. */
    bool m_authenticated = false;
    /** Owns the socket, or is null once the connection is closed. */
    sd_event_source* m_source = nullptr;
    /** One byte longer than the MTU, so a longer packet shows up as an overflow. */
    std::vector<std::uint8_t> m_buffer;
};

} // namespace hop::daemon::ble

#endif // HOP_DAEMON_SRC_BLE_CONNECTION_HPP
