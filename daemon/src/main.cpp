#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <systemd/sd-bus.h>
#include <systemd/sd-journal.h>

/** Log to the journal under systemd and to stderr otherwise. */
static void log_message(int priority, const char* message, const char* detail = "") {
    if (std::getenv("INVOCATION_ID") && sd_journal_print(priority, "%s%s", message, detail) >= 0) {
        return;
    }

    std::fprintf(stderr, "hopd: %s%s\n", message, detail);
}

/** Check whether hopd can open the system D-Bus connection. */
int main() {
    sd_bus* bus = nullptr;
    const int result = sd_bus_open_system(&bus);
    if (result < 0) {
        log_message(LOG_ERR, "Cannot open system D-Bus: ", std::strerror(-result));
        return 1;
    }

    log_message(LOG_INFO, "Opened system D-Bus connection");
    sd_bus_flush_close_unref(bus);
    return 0;
}
