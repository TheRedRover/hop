#ifndef HOP_DAEMON_SRC_BLE_SOCKET_WATCH_HPP
#define HOP_DAEMON_SRC_BLE_SOCKET_WATCH_HPP

#include "hop/systemd/handle.hpp"
#include <systemd/sd-event.h>

namespace hop::daemon::ble {

/**
 * Watch a socket for input on the event loop and let the event source own it, so releasing the
 * source also closes the socket.
 *
 * @param event The loop that calls the handler.
 * @param source Receives the event source.
 * @param fd The socket. It is closed on failure too, so the caller never owns it afterwards.
 * @param handler Called when input is ready or the peer hangs up.
 * @param userdata Passed to the handler.
 * @return 0, or a negative errno-style value.
 */
[[nodiscard]]
int watch_socket(sd_event* event, systemd::EventSource& source, int fd,
                 sd_event_io_handler_t handler, void* userdata);

} // namespace hop::daemon::ble

#endif // HOP_DAEMON_SRC_BLE_SOCKET_WATCH_HPP
