#ifndef HOP_DAEMON_SRC_SYSTEMD_BUS_ERROR_HPP
#define HOP_DAEMON_SRC_SYSTEMD_BUS_ERROR_HPP

#include <string_view>
#include <systemd/sd-bus.h>

namespace hop::daemon::systemd {

/**
 * Owns the error that a blocking sd-bus call fills in and frees it on scope exit.
 * sd-bus requires an unset error for every call, so use a fresh one per call.
 */
class BusError {
  public:
    BusError() = default;

    BusError(const BusError&)            = delete;
    BusError& operator=(const BusError&) = delete;

    /** Free the name and message that a failed call stored. */
    ~BusError() {
        sd_bus_error_free(&m_error);
    }

    /** Return the error for a blocking call to fill in, or for log_bus_error() to read. */
    [[nodiscard]]
    sd_bus_error* get() noexcept {
        return &m_error;
    }

  private:
    sd_bus_error m_error = SD_BUS_ERROR_NULL;
};

/** Return the error message, or the error name if the peer sent no message. */
[[nodiscard]]
std::string_view error_text(const sd_bus_error* error);

/** Log a failed D-Bus call: the operation, then error_text(). */
void log_bus_error(std::string_view operation, const sd_bus_error* error);

} // namespace hop::daemon::systemd

#endif // HOP_DAEMON_SRC_SYSTEMD_BUS_ERROR_HPP
