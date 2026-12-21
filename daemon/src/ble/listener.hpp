#ifndef HOP_DAEMON_SRC_BLE_LISTENER_HPP
#define HOP_DAEMON_SRC_BLE_LISTENER_HPP

#include "ble/connection.hpp"
#include "event/registration.hpp"
#include "hop/security/device_key.hpp"
#include "provisioning/request_handler.hpp"
#include <cstdint>
#include <memory>
#include <systemd/sd-event.h>

namespace hop::daemon::ble {

/**
 * Accept one configurator at a time on the HOP L2CAP channel.
 *
 * The listener rejects additional peers while the current socket is open.
 * Each new connection authenticates the configurator through TLS.
 */
class Listener {
  public:
    /**
     * Bind the PSM and arrange for asynchronous connection handling on the event loop.
     *
     * @param event Borrowed loop that dispatches incoming connections.
     * @param key The device ID and setup secret that key every TLS session. Must outlive the
     *            listener.
     * @param handler Receives the requests of every connection. Must outlive the listener.
     * @param error Receives a negative errno value on failure, for example -EADDRINUSE.
     * @return The listener, or nullptr on error.
     */
    [[nodiscard]]
    static std::unique_ptr<Listener> create(sd_event* event, const security::DeviceKey& key,
                                            provisioning::RequestHandler& handler, int& error);

    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;

    /** Stop accepting peers and release the current connection. */
    ~Listener() = default;

  private:
    /** Borrow the loop, device key and handler shared by incoming connections. */
    Listener(sd_event* event, const security::DeviceKey& key,
             provisioning::RequestHandler& handler);

    /** Accept one peer for an asynchronous TLS handshake or reject it if busy. */
    void on_incoming(int fd);

    sd_event* m_event;
    const security::DeviceKey& m_key;
    provisioning::RequestHandler& m_handler;

    /** Owns the listening socket. */
    event::Source m_listening;

    /** The latest connection. It may already be closed; the next accepted one replaces it. */
    std::shared_ptr<Connection> m_connection;
};

} // namespace hop::daemon::ble

#endif // HOP_DAEMON_SRC_BLE_LISTENER_HPP
