#include "dbus/message.hpp"
#include "hop/log/log.hpp"

namespace hop::daemon::dbus {

std::string_view error_text(const sd_bus_error* error) {
    return error->message ? error->message : error->name;
}

void log_error(std::string_view operation, const sd_bus_error* error) {
    log::message(LOG_ERR, operation, error_text(error));
}

int read_paths(sd_bus_message* message, std::vector<std::string>& paths) {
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

    return sd_bus_message_exit_container(message);
}

} // namespace hop::daemon::dbus
