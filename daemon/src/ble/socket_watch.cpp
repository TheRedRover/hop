#include "ble/socket_watch.hpp"
#include <sys/epoll.h>
#include <unistd.h>

namespace hop::daemon::ble {

int watch_socket(sd_event* event, systemd::EventSource& source, int fd,
                 sd_event_io_handler_t handler, void* userdata) {
    int result =
        sd_event_add_io(event, source.reset_and_get_address(), fd, EPOLLIN, handler, userdata);
    if (result < 0) {
        close(fd);
        return result;
    }

    // From here on, releasing the source closes the socket.
    result = sd_event_source_set_io_fd_own(source.get(), 1);
    if (result < 0) {
        source.reset();
        close(fd);
    }

    return result;
}

} // namespace hop::daemon::ble
