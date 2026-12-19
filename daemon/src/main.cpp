#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <systemd/sd-bus.h>
#include <systemd/sd-daemon.h>
#include <systemd/sd-event.h>
#include <systemd/sd-journal.h>

namespace {

/** Log to the journal under systemd and to stderr otherwise. */
void log_message(int priority, const char* message, const char* detail = "") {
    if (std::getenv("INVOCATION_ID") && sd_journal_print(priority, "%s%s", message, detail) >= 0) {
        return;
    }

    std::fprintf(stderr, "hopd: %s%s\n", message, detail);
}

/** Log a failed operation with its negative errno value. */
void log_failure(const char* operation, int error) {
    log_message(LOG_ERR, operation, std::strerror(-error));
}

/** Release the event loop. */
struct EventReleaser {
    void operator()(sd_event* event) const noexcept {
        sd_event_unref(event);
    }
};

using EventPtr = std::unique_ptr<sd_event, EventReleaser>;

/** Flush pending messages and close the bus. */
struct BusCloser {
    void operator()(sd_bus* bus) const noexcept {
        sd_bus_flush_close_unref(bus);
    }
};

using BusPtr = std::unique_ptr<sd_bus, BusCloser>;

} // namespace

/** Run hopd until systemd or the user stops it. */
int main() {
    sd_event* raw_event = nullptr;
    int error = sd_event_new(&raw_event);
    if (error < 0) {
        log_failure("Cannot create the event loop: ", error);
        return EXIT_FAILURE;
    }

    const EventPtr event(raw_event);
    // Block SIGTERM and SIGINT and stop the loop with a success status when one arrives.
    error = sd_event_set_signal_exit(event.get(), true);
    if (error < 0) {
        log_failure("Cannot handle stop signals: ", error);
        return EXIT_FAILURE;
    }

    // Declared after the loop so that the bus is closed first.
    sd_bus* raw_bus = nullptr;
    error = sd_bus_open_system(&raw_bus);
    if (error < 0) {
        log_failure("Cannot open system D-Bus: ", error);
        return EXIT_FAILURE;
    }

    const BusPtr bus(raw_bus);
    error = sd_bus_attach_event(bus.get(), event.get(), SD_EVENT_PRIORITY_NORMAL);
    if (error < 0) {
        log_failure("Cannot attach D-Bus to the event loop: ", error);
        return EXIT_FAILURE;
    }

    // Without the bus hopd can reach neither NetworkManager nor BlueZ. Stop the loop with a
    // failure status so that systemd starts hopd again.
    error = sd_bus_set_exit_on_disconnect(bus.get(), true);
    if (error < 0) {
        log_failure("Cannot exit on D-Bus disconnect: ", error);
        return EXIT_FAILURE;
    }

    log_message(LOG_INFO, "Ready");
    sd_notify(0, "READY=1");
    const int status = sd_event_loop(event.get());
    sd_notify(0, "STOPPING=1");

    if (status < 0) {
        log_failure("Event loop failed: ", status);
        return EXIT_FAILURE;
    }

    return status;
}
