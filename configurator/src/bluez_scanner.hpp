#ifndef HOP_CONFIGURATOR_SRC_BLUEZ_SCANNER_HPP
#define HOP_CONFIGURATOR_SRC_BLUEZ_SCANNER_HPP

#include "hop/systemd/handle.hpp"
#include "hop/transport/ble/address.hpp"
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <systemd/sd-bus.h>
#include <thread>
#include <utility>
#include <vector>

namespace hop::configurator {

/**
 * Receive what the scanner finds. Both handlers must be set. They are called on the scanner's
 * thread, so they must be thread-safe.
 */
struct ScanHandlers {
    std::function<void(const std::vector<std::string>& device_ids)>
        on_nearby; ///< The HOP devices in range changed: all of them now, sorted.
    std::function<void(int error)> on_failure; ///< BlueZ failed, so the scan has stopped.
};

/**
 * Runs LE discovery on the first Bluetooth adapter and reports the HOP devices in range, from
 * its own thread, until it is destroyed. A device that stops advertising leaves the report once
 * BlueZ forgets it, about half a minute later.
 *
 * It asks BlueZ for all its devices twice a second. Following BlueZ's signals instead would need
 * an event loop, and a device's name may arrive in a later signal than the device itself.
 */
class BluezScanner {
  public:
    /**
     * Start scanning over a new system bus connection.
     *
     * @param handlers Receive the devices in range and a failure.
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
     * @param handlers Receive the devices in range and a failure.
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

    /**
     * Return the address of a device the scanner has reported, or nullopt for any other. A
     * device that has gone keeps its address, so an attempt can still reach it if it comes back
     * before BlueZ hears it again. It may be called from any thread, such as by attempts that
     * open channels.
     */
    [[nodiscard]]
    std::optional<hop::transport::ble::Address> address_of(const std::string& device_id) const;

    /**
     * Drop the BLE link to a device the scanner has reported. BlueZ keeps the link after the last
     * channel closes, and it never forgets a connected device, so without this the device would
     * look in range long after it stopped advertising. It may be called from any thread, and it
     * returns once BlueZ has answered.
     *
     * @return 0, -EHOSTDOWN for a device the scanner never reported, or the error of the call.
     */
    int disconnect(const std::string& device_id);

  private:
    /** What the scanner keeps of a device it has reported. */
    struct KnownDevice {
        hop::transport::ble::Address address; ///< Where channels connect to.
        std::string path;                     ///< Its BlueZ object.
    };

    /** Keep the handlers until the scan begins. */
    explicit BluezScanner(ScanHandlers handlers) : m_handlers(std::move(handlers)) {}

    /** Find the adapter, start discovery and the thread. Return 0 or a negative errno. */
    [[nodiscard]]
    int begin(sd_bus* bus);

    /** Keep the address and the object of a device. */
    void remember(const std::string& device_id, KnownDevice device);

    /** Report the devices in range until stopped or until BlueZ fails, then stop discovery. */
    void scan(const std::stop_token& stop);

    ScanHandlers m_handlers;
    hop::systemd::Bus m_own_bus; // Set only when the scanner opened the system bus itself.
    sd_bus* m_bus = nullptr;
    std::mutex m_bus_mutex; // The thread and disconnect() share the bus, which is not thread-safe.
    std::string m_adapter;
    mutable std::mutex m_mutex; // Guards the devices, which other threads read.
    std::map<std::string, KnownDevice> m_devices;
    std::jthread m_thread; // Last, so it stops before the members it uses go away.
};

} // namespace hop::configurator

#endif // HOP_CONFIGURATOR_SRC_BLUEZ_SCANNER_HPP
