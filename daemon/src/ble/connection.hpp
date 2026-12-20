#ifndef HOP_DAEMON_SRC_BLE_CONNECTION_HPP
#define HOP_DAEMON_SRC_BLE_CONNECTION_HPP

#include "provisioning/request_handler.hpp"
#include "provisioning/session.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <systemd/sd-event.h>
#include <vector>

namespace hop::daemon::ble {

/**
 * One configurator connection on a packet socket.
 *
 * Each packet carries one provisioning message. Requests go to the handler together with this
 * connection, which then carries the replies. The connection closes its socket when the peer
 * leaves, sends a packet that is not a request, or stops reading replies. The object stays
 * alive after that and drops later replies, so the owner decides when to release it.
 */
class Connection final : public provisioning::Session,
                         public std::enable_shared_from_this<Connection> {
  public:
    /**
     * Take a connected SOCK_SEQPACKET socket and watch it on the event loop.
     *
     * @param mtu The largest packet the peer may send.
     * @param error Receives a negative errno value on failure. fd is closed then.
     * @return The connection, or nullptr on error.
     */
    [[nodiscard]]
    static std::shared_ptr<Connection> create(sd_event* event, int fd, std::size_t mtu,
                                              provisioning::RequestHandler& handler, int& error);

    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;
    ~Connection() override;

    /** Encode and send a reply. Closes the connection if the reply cannot be sent. */
    void send(hop::provisioning::Message reply) override;

    /** Check whether the socket is still open. */
    [[nodiscard]]
    bool is_open() const noexcept;

  private:
    Connection(provisioning::RequestHandler& handler, std::size_t mtu);

    /** Read one packet and pass the request it carries to the handler. */
    static int on_readable(sd_event_source* source, int fd, std::uint32_t events, void* userdata);

    /** Pass a request to the handler, or close the connection for any other message. */
    void dispatch(hop::provisioning::Message message);

    /** Close the socket. Later replies are dropped. */
    void close();

    provisioning::RequestHandler& m_handler;
    /** Owns the socket, or is null once the connection is closed. */
    sd_event_source* m_source = nullptr;
    /** One byte longer than the MTU, so a longer packet shows up as an overflow. */
    std::vector<std::uint8_t> m_buffer;
};

} // namespace hop::daemon::ble

#endif // HOP_DAEMON_SRC_BLE_CONNECTION_HPP
