#ifndef HOP_CONFIGURATOR_TESTS_FAKE_BLUEZ_HPP
#define HOP_CONFIGURATOR_TESTS_FAKE_BLUEZ_HPP

#include "hop/systemd/handle.hpp"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <mutex>
#include <string>
#include <systemd/sd-bus.h>
#include <thread>
#include <vector>

namespace hop::configurator::fake {

/** A device as the fake BlueZ lists it. */
struct FakeBluezDevice {
    std::string name;                               ///< The advertised name.
    std::string address      = "B8:27:EB:D6:41:8F"; ///< The Bluetooth address.
    std::string address_type = "public";            ///< Public, or random for a private address.
    bool in_range = true; ///< False leaves out RSSI, as for a device remembered from earlier.
};

/**
 * Serves the part of BlueZ's D-Bus API that the scanner uses, over a private socket pair, so
 * tests never touch the real Bluetooth stack. It answers from its own thread.
 *
 * Devices are listed only while discovery runs, as BlueZ adds them when it hears them. Configure
 * the plain fields before start(), and read the records after stop() unless they are atomic.
 */
class FakeBluez {
  public:
    // Configuration.
    bool has_adapter      = true;  ///< False lists no adapter.
    bool refuse_discovery = false; ///< StartDiscovery fails, as with Bluetooth off.
    int fail_lists_from   = -1;    ///< GetManagedObjects fails from this call on; -1 never.

    // Records.
    std::string transport_filter;          ///< The Transport of the last discovery filter.
    std::atomic<bool> discovering = false; ///< Discovery started and did not stop.

    FakeBluez() = default;

    FakeBluez(const FakeBluez&)            = delete;
    FakeBluez& operator=(const FakeBluez&) = delete;

    /** Stop serving before the client bus closes. */
    ~FakeBluez();

    /** Start serving on a thread and connect the client bus. Return false if setup fails. */
    [[nodiscard]]
    bool start();

    /** Stop serving and join the thread. Calling it again does nothing. */
    void stop();

    /** The client end, as the scanner would use the system bus. */
    [[nodiscard]]
    sd_bus* bus() const noexcept {
        return m_client.get();
    }

    /** Add a device at any time, as if it was just switched on. */
    void add_device(FakeBluezDevice device);

    /** Remove the devices with this name, as BlueZ does once it stops hearing a device. */
    void remove_device(const std::string& name);

    /** Return how many GetManagedObjects calls were answered so far. */
    [[nodiscard]]
    int lists() const;

    /** Return the object of every device that Disconnect was called on, in order. */
    [[nodiscard]]
    std::vector<std::string> disconnected() const;

    /** Wait until `count` GetManagedObjects calls were answered. Return false on timeout. */
    [[nodiscard]]
    bool wait_for_lists(int count, std::chrono::milliseconds timeout);

  private:
    /** Set up the server bus and run its loop until stop(). Runs on the thread. */
    void serve(int fd, std::promise<int>& ready);

    /** Answer one method call. */
    static int on_call(sd_bus_message* call, void* userdata, sd_bus_error* error);

    /** Reply to GetManagedObjects with the adapter and the devices heard so far. */
    int list_objects(sd_bus_message* call);

    /** Record the Transport of a SetDiscoveryFilter call, a{sv}. */
    int read_filter(sd_bus_message* call);

    mutable std::mutex m_mutex; // Guards the members below it.
    std::condition_variable m_listed;
    std::vector<FakeBluezDevice> m_devices;
    int m_lists = 0;
    std::vector<std::string> m_disconnected;

    // The peer never authenticates once the fake stops, so closing must not wait to flush.
    systemd::Handle<sd_bus*, sd_bus_close_unref> m_client;
    std::thread m_thread;
    int m_stop_fd = -1;
};

} // namespace hop::configurator::fake

#endif // HOP_CONFIGURATOR_TESTS_FAKE_BLUEZ_HPP
