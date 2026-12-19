#ifndef HOP_DAEMON_SRC_BLE_LISTENER_HPP
#define HOP_DAEMON_SRC_BLE_LISTENER_HPP

#include <cstdint>
#include <memory>
#include <systemd/sd-event.h>
#include <vector>

namespace hop::daemon::ble {

/**
 * Accepts configurator connections on the HOP L2CAP channel.
 *
 * Listens on an LE L2CAP connection-oriented channel at the fixed PSM without link security,
 * so the kernel never starts pairing. Serves one connection at a time and closes later ones at
 * once, so replies always reach the configurator that is connected. Until the session layer
 * exists, the connection sends every packet back to the configurator.
 */
class Listener {
  public:
    /**
     * Bind and listen on the PSM and watch the socket on the event loop.
     *
     * @param error Receives a negative errno value on failure, for example -EADDRINUSE.
     * @return The listener, or nullptr on error.
     */
    [[nodiscard]]
    static std::unique_ptr<Listener> create(sd_event* event, int& error);

    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;
    ~Listener();

  private:
    Listener() = default;

    /** Accept a pending connection, or close it if another one is open. */
    static int on_incoming(sd_event_source* source, int fd, std::uint32_t events, void* userdata);

    /** Echo the packets of the open connection and close it when the peer leaves. */
    static int on_readable(sd_event_source* source, int fd, std::uint32_t events, void* userdata);

    /** Close the open connection, if any. */
    void close_connection();

    /** Owns the listening socket. */
    sd_event_source* m_listening = nullptr;
    /** Owns the socket of the open connection, or is null. */
    sd_event_source* m_connection = nullptr;
    /** Sized to the connection's MTU, because a shorter read would drop the rest of a packet. */
    std::vector<char> m_buffer;
};

} // namespace hop::daemon::ble

#endif // HOP_DAEMON_SRC_BLE_LISTENER_HPP
