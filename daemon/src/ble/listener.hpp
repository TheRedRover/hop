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
 * Accepts configurator connections on the HOP L2CAP channel.
 *
 * Listens on an LE L2CAP connection-oriented channel at the fixed PSM without link security,
 * so the kernel never starts pairing. Each accepted socket goes to a new Connection, which
 * passes its requests to the handler. Only one connection is served at a time: a configurator
 * that arrives while another is connected is closed at once, so replies always reach the
 * configurator that is connected.
 */
class Listener {
  public:
    /**
     * Bind and listen on the PSM and watch the socket on the event loop.
     *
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
    ~Listener() = default;

  private:
    Listener(sd_event* event, const security::DeviceKey& key,
             provisioning::RequestHandler& handler);

    /** The listening socket has a pending connection: hand it to a Connection or close it. */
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
