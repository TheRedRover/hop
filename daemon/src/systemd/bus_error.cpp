#include "systemd/bus_error.hpp"
#include "hop/log/log.hpp"

namespace hop::daemon::systemd {

std::string_view error_text(const sd_bus_error* error) {
    if (error->message != nullptr) {
        return error->message;
    }

    if (error->name != nullptr) {
        return error->name;
    }

    return "unknown D-Bus error";
}

void log_bus_error(std::string_view operation, const sd_bus_error* error) {
    log::message(LOG_ERR, operation, error_text(error));
}

} // namespace hop::daemon::systemd
