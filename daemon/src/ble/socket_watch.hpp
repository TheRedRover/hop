#ifndef HOP_DAEMON_SRC_BLE_SOCKET_WATCH_HPP
#define HOP_DAEMON_SRC_BLE_SOCKET_WATCH_HPP

#include <systemd/sd-event.h>

namespace hop::daemon::ble {

/**
 * Watch a socket for input on the event loop and make the source own it.
 *
 * @param event Borrowed loop that dispatches socket input asynchronously.
 * @param source Receives the event source that owns the socket.
 * @param fd Socket transferred to the event source.
 * @param handler Called when input is ready.
 * @param userdata Borrowed context passed to the handler.
 * @return 0 on success, or a negative errno value. fd is closed on failure too.
 */
[[nodiscard]]
int watch_socket_async(sd_event* event, sd_event_source** source, int fd,
                       sd_event_io_handler_t handler, void* userdata);

} // namespace hop::daemon::ble

#endif // HOP_DAEMON_SRC_BLE_SOCKET_WATCH_HPP
