#include "ble/socket_watch.hpp"
#include <sys/epoll.h>
#include <unistd.h>

namespace hop::daemon::ble {

int watch_socket_async(sd_event* event, sd_event_source** source, int fd,
                       sd_event_io_handler_t handler, void* userdata) {
    int result = sd_event_add_io(event, source, fd, EPOLLIN, handler, userdata);
    if (result < 0) {
        close(fd);
        return result;
    }

    result = sd_event_source_set_io_fd_own(*source, 1);
    if (result < 0) {
        *source = sd_event_source_disable_unref(*source);
        close(fd);
    }

    return result;
}

} // namespace hop::daemon::ble
