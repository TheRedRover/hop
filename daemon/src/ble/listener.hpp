#ifndef HOP_DAEMON_SRC_BLE_LISTENER_HPP
#define HOP_DAEMON_SRC_BLE_LISTENER_HPP

#include "ble/connection.hpp"
#include "hop/security/tls_session.hpp"
#include "hop/systemd/handle.hpp"
#include "provisioning/request_handler.hpp"
#include <memory>
#include <systemd/sd-event.h>

namespace hop::daemon::ble {

/**
 * Accepts configurators on the HOP L2CAP channel, one at a time.
 *
 * A second configurator is turned away while the first one's socket is open, so two people
 * cannot configure the device at once.
 */
class Listener {
  public:
    /**
     * Listen on the HOP PSM and accept configurators on the event loop.
     *
     * @param event The loop that runs the listening socket and every connection.
     * @param credentials The device ID and key that configurators must prove. They must outlive
     *                    the listener.
     * @param handler Receives the requests of every connection. It must outlive the listener.
     * @param error Receives a negative errno on failure, for example -EADDRINUSE.
     * @return The listener, or nullptr if error is set.
     */
    [[nodiscard]]
    static std::unique_ptr<Listener> create(sd_event* event,
                                            const hop::security::TlsCredentials& credentials,
                                            provisioning::RequestHandler& handler, int& error);

    Listener(const Listener&)            = delete;
    Listener& operator=(const Listener&) = delete;

    /** Stop listening and close the current connection. */
    ~Listener() = default;

  private:
    /** Keep what every new connection needs. */
    Listener(sd_event* event, const hop::security::TlsCredentials& credentials,
             provisioning::RequestHandler& handler);

    /** Accept a waiting configurator, or turn it away if another one is connected. */
    void on_incoming(int fd);

    sd_event* m_event;
    const hop::security::TlsCredentials& m_credentials;
    provisioning::RequestHandler& m_handler;

    // The latest connection. It may be closed already, and the next accepted one replaces it.
    std::shared_ptr<Connection> m_connection;

    // Owns the listening socket. Declared last, so it closes first and lets no configurator in
    // while the current connection closes.
    systemd::EventSource m_socket;
};

} // namespace hop::daemon::ble

#endif // HOP_DAEMON_SRC_BLE_LISTENER_HPP
