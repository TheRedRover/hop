#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <systemd/sd-bus.h>
#include <systemd/sd-journal.h>

/** Log to the journal under systemd and to stderr otherwise. */
static void log_message(int priority, const std::string& message) {
    if (std::getenv("INVOCATION_ID") && sd_journal_print(priority, "%s", message.c_str()) >= 0) {
        return;
    }

    std::cerr << "hopd: " << message << '\n';
}

/** Check whether hopd can open the system D-Bus connection. */
int main() {
    sd_bus* bus = nullptr;
    const int result = sd_bus_open_system(&bus);
    if (result < 0) {
        log_message(LOG_ERR, std::string("Cannot open system D-Bus: ") + std::strerror(-result));
        return 1;
    }

    log_message(LOG_INFO, "Opened system D-Bus connection");
    sd_bus_flush_close_unref(bus);
    return 0;
}
