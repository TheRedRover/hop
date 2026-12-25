#ifndef HOP_DAEMON_SRC_BLE_ADVERTISEMENT_HPP
#define HOP_DAEMON_SRC_BLE_ADVERTISEMENT_HPP

#include "hop/systemd/handle.hpp"
#include <functional>
#include <memory>
#include <string>
#include <systemd/sd-bus.h>

namespace hop::daemon::ble {

/**
 * Advertises the device name through BlueZ, so configurators nearby can find the device and
 * connect to it.
 *
 * hopd exports an advertisement object on the bus, finds an adapter that can advertise, and
 * registers the object with it. BlueZ then reads the properties and broadcasts them. BlueZ drops
 * the advertisement when hopd leaves the bus.
 */
class Advertisement {
  public:
    /** Called when advertising stops after the registration was sent. */
    using StopHandler = std::function<void()>;

    /**
     * Export the advertisement and ask BlueZ to broadcast it through the first adapter that can.
     *
     * @param bus The system bus. The event loop delivers the BlueZ replies.
     * @param local_name The name to advertise.
     * @param on_stopped Called if no adapter can advertise, BlueZ rejects the advertisement, or
     *                   BlueZ releases it later. The reason is already logged.
     * @param error Receives a negative errno on failure.
     * @return The advertisement, or nullptr if error is set.
     */
    [[nodiscard]]
    static std::unique_ptr<Advertisement> create(sd_bus* bus, std::string local_name,
                                                 StopHandler on_stopped, int& error);

    Advertisement(const Advertisement&)            = delete;
    Advertisement& operator=(const Advertisement&) = delete;

    /** Remove the object from the bus and ignore pending BlueZ replies. */
    ~Advertisement() = default;

  private:
    /** Keep the bus for the registration and the name for BlueZ to read. */
    Advertisement(sd_bus* bus, std::string local_name, StopHandler on_stopped);

    /** Register with the first adapter that can advertise, or report that none can. */
    void on_objects_listed(sd_bus_message* reply);

    /** Report a failed registration. */
    void on_registered(sd_bus_message* reply);

    /** Answer BlueZ, which stopped broadcasting, and report it. */
    void on_release(sd_bus_message* call);

    /** Append the name to a property reply. */
    int append_local_name(sd_bus_message* reply);

    sd_bus* m_bus;
    std::string m_local_name;
    StopHandler m_on_stopped;

    // The exported object.
    systemd::BusSlot m_object;

    // The pending BlueZ call: the adapter list, then the registration.
    systemd::BusSlot m_pending_call;
};

} // namespace hop::daemon::ble

#endif // HOP_DAEMON_SRC_BLE_ADVERTISEMENT_HPP
