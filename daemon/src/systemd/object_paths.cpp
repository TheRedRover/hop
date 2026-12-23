#include "systemd/object_paths.hpp"

namespace hop::daemon::systemd {

int read_object_paths(sd_bus_message* message, std::vector<std::string>& paths) {
    int result = sd_bus_message_enter_container(message, 'a', "o");
    if (result < 0) {
        return result;
    }

    const char* path = nullptr;
    while ((result = sd_bus_message_read(message, "o", &path)) > 0) {
        paths.emplace_back(path);
    }

    if (result < 0) {
        return result;
    }

    // exit_container() returns 1 on success, but callers expect 0.
    result = sd_bus_message_exit_container(message);
    return result < 0 ? result : 0;
}

} // namespace hop::daemon::systemd
