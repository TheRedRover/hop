#ifndef HOP_DAEMON_SRC_BLE_ADVERTISEMENT_HPP
#define HOP_DAEMON_SRC_BLE_ADVERTISEMENT_HPP

#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <systemd/sd-bus.h>

namespace hop::daemon::ble {

/**
 * Advertises the device to configurators through BlueZ.
 *
 * The object exports an org.bluez.LEAdvertisement1 object on the bus, finds an adapter that
 * can advertise and registers the object with it. BlueZ then reads its properties and
 * advertises a connectable packet with the local name. BlueZ removes the advertisement itself
 * when hopd disconnects from the bus.
 */
class Advertisement {
  public:
    /** Receives the reason when no adapter can advertise or BlueZ drops the advertisement. */
    using Failure = std::function<void(std::string_view reason)>;

    /**
     * Export the advertisement object on the bus. Nothing is advertised until
     * register_async().
     *
     * @param error Receives a negative errno value on failure.
     * @return The advertisement, or nullptr on error.
     */
    [[nodiscard]]
    static std::unique_ptr<Advertisement> create(sd_bus* bus, std::string local_name, int& error);

    Advertisement(const Advertisement&) = delete;
    Advertisement& operator=(const Advertisement&) = delete;
    ~Advertisement();

    /**
     * Ask BlueZ for an adapter that can advertise and register with it. The lookup and the
     * registration finish later on the event loop. Their failures, and a later release by
     * BlueZ, go to on_failure.
     *
     * @return 0 if the request was sent, or a negative errno value.
     */
    [[nodiscard]]
    int register_async(Failure on_failure);

  private:
    Advertisement(sd_bus* bus, std::string local_name);

    /** The reply to GetManagedObjects from register_async(): pick an adapter, register with it. */
    static int on_adapters_listed(sd_bus_message* reply, void* userdata, sd_bus_error* error);

    /** The reply to RegisterAdvertisement from on_adapters_listed(). */
    static int on_registered(sd_bus_message* reply, void* userdata, sd_bus_error* error);

    /** BlueZ calls Release when it removes the advertisement, for example with the adapter. */
    static int on_release(sd_bus_message* call, void* userdata, sd_bus_error* error);

    /** Return the LocalName property. */
    static int get_local_name(sd_bus* bus, const char* path, const char* interface,
                              const char* property, sd_bus_message* reply, void* userdata,
                              sd_bus_error* error);

    sd_bus* m_bus;
    std::string m_local_name;
    Failure m_on_failure;
    /** Keeps the object exported. */
    sd_bus_slot* m_object = nullptr;
    /** Keeps the handler of the pending BlueZ call. Released with this object. */
    sd_bus_slot* m_pending = nullptr;
};

} // namespace hop::daemon::ble

#endif // HOP_DAEMON_SRC_BLE_ADVERTISEMENT_HPP
