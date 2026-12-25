#ifndef HOP_CONFIGURATOR_SRC_BLUEZ_SCANNER_HPP
#define HOP_CONFIGURATOR_SRC_BLUEZ_SCANNER_HPP

#include "hop/systemd/handle.hpp"
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <systemd/sd-bus.h>
#include <thread>
#include <utility>

namespace hop::configurator {

/**
 * Receive what the scanner finds. Both handlers must be set. They are called on the scanner's
 * thread, so they must be thread-safe.
 */
struct ScanHandlers {
    std::function<void(const std::string& device_id)>
        on_found;                              ///< A HOP device is in range, reported once.
    std::function<void(int error)> on_failure; ///< BlueZ failed, so the scan has stopped.
};

/**
 * Runs LE discovery on the first Bluetooth adapter and reports the HOP devices in range, from
 * its own thread, until it is destroyed.
 *
 * It asks BlueZ for all its devices twice a second. Following BlueZ's signals instead would need
 * an event loop, and a device's name may arrive in a later signal than the device itself.
 */
class BluezScanner {
  public:
    /**
     * Start scanning over a new system bus connection.
     *
     * @param handlers Receive the devices found and a failure.
     * @param error Set to -ENODEV without an adapter, or the error of a failed BlueZ call, such
     *              as when Bluetooth is off.
     * @return The scanner, or nullptr if error is set.
     */
    [[nodiscard]]
    static std::unique_ptr<BluezScanner> start(ScanHandlers handlers, int& error);

    /**
     * Start scanning over a given bus connection, such as one to a fake BlueZ.
     *
     * @param bus The connection, which must outlive the scanner and serve nobody else meanwhile.
     * @param handlers Receive the devices found and a failure.
     * @param error Set as by the other start().
     * @return The scanner, or nullptr if error is set.
     */
    [[nodiscard]]
    static std::unique_ptr<BluezScanner> start(sd_bus* bus, ScanHandlers handlers, int& error);

    /** Stop the thread, then stop discovery. Never destroy the scanner from a handler, because
     * its thread cannot wait for itself. */
    ~BluezScanner() = default;

    BluezScanner(const BluezScanner&)            = delete;
    BluezScanner& operator=(const BluezScanner&) = delete;

  private:
    /** Keep the handlers until the scan begins. */
    explicit BluezScanner(ScanHandlers handlers) : m_handlers(std::move(handlers)) {}

    /** Find the adapter, start discovery and the thread. Return 0 or a negative errno. */
    [[nodiscard]]
    int begin(sd_bus* bus);

    /** Report new devices until stopped or until BlueZ fails, then stop discovery. */
    void scan(const std::stop_token& stop);

    ScanHandlers m_handlers;
    hop::systemd::Bus m_own_bus; // Set only when the scanner opened the system bus itself.
    sd_bus* m_bus = nullptr;
    std::string m_adapter;
    std::jthread m_thread; // Last, so it stops before the members it uses go away.
};

} // namespace hop::configurator

#endif // HOP_CONFIGURATOR_SRC_BLUEZ_SCANNER_HPP
