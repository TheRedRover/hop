#ifndef HOP_DAEMON_SRC_BLE_ADVERTISEMENT_HPP
#define HOP_DAEMON_SRC_BLE_ADVERTISEMENT_HPP

#include "event/registration.hpp"
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <systemd/sd-bus.h>

namespace hop::daemon::ble {

/**
 * Expose the device name to nearby configurators through BlueZ.
 *
 * create() exports a local D-Bus object. register_async() selects an adapter
 * and asks BlueZ to advertise it. Closing the bus connection ends advertising.
 */
class Advertisement {
  public:
    /** Receives lookup and registration errors and any subsequent release by BlueZ. */
    using Failure = std::function<void(std::string_view reason)>;

    /**
     * Export the advertisement object on the bus. Nothing is advertised until
     * register_async().
     *
     * @param bus Borrowed connection to BlueZ.
     * @param local_name Device name exposed to nearby configurators.
     * @param error Receives a negative errno value on failure.
     * @return The advertisement, or nullptr on error.
     */
    [[nodiscard]]
    static std::unique_ptr<Advertisement> create(sd_bus* bus, std::string local_name, int& error);

    Advertisement(const Advertisement&) = delete;
    Advertisement& operator=(const Advertisement&) = delete;

    /** Remove the local D-Bus object and cancel pending BlueZ callbacks. */
    ~Advertisement() = default;

    /**
     * Find a suitable adapter and register the advertisement asynchronously.
     * The event loop sends lookup failures, registration failures and later releases
     * by BlueZ to on_failure.
     *
     * @return 0 if the request was sent, or a negative errno value.
     */
    [[nodiscard]]
    int register_async(Failure on_failure);

  private:
    /** Keep the local name available for BlueZ property requests. */
    Advertisement(sd_bus* bus, std::string local_name);

    /** Choose an adapter and request asynchronous registration with BlueZ. */
    void on_adapters_listed(sd_bus_message* reply);

    /** Notify the failure handler if BlueZ rejected the registration. */
    void on_registered(sd_bus_message* reply);

    /** Acknowledge the BlueZ release request and notify the failure handler. */
    void on_release(sd_bus_message* call);

    /** Append the local name to the D-Bus property reply. */
    int get_local_name(sd_bus_message* reply) const;

    sd_bus* m_bus;
    std::string m_local_name;
    Failure m_on_failure;

    /** Keeps the object exported. */
    event::BusSlot m_object;

    /** Keeps the handler of the pending BlueZ call. Released with this object. */
    event::BusSlot m_pending;
};

} // namespace hop::daemon::ble

#endif // HOP_DAEMON_SRC_BLE_ADVERTISEMENT_HPP
