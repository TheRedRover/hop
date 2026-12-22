#ifndef HOP_DAEMON_TESTS_WIFI_FAKE_NETWORK_MANAGER_HPP
#define HOP_DAEMON_TESTS_WIFI_FAKE_NETWORK_MANAGER_HPP

#include "systemd/handle.hpp"
#include <cstdint>
#include <future>
#include <string>
#include <string_view>
#include <systemd/sd-bus.h>
#include <thread>
#include <vector>

namespace hop::daemon::wifi::fake {

/** A network device as the fake NetworkManager reports it. */
struct FakeDevice {
    std::string path;          ///< Object path.
    std::uint32_t type = 0;    ///< NetworkManager device type, such as NM_DEVICE_TYPE_WIFI.
    bool type_readable = true; ///< False makes reading DeviceType fail with AccessDenied.
};

/**
 * Serves the part of NetworkManager's D-Bus API that hopd uses, over a private socket pair.
 *
 * It answers from its own thread, because hopd blocks on some calls. Configure it before
 * start() and read what it recorded after stop().
 */
class FakeNetworkManager {
  public:
    /** The devices that GetDevices lists, in order. */
    std::vector<FakeDevice> devices;

    FakeNetworkManager() = default;

    FakeNetworkManager(const FakeNetworkManager&)            = delete;
    FakeNetworkManager& operator=(const FakeNetworkManager&) = delete;

    /** Stop serving before the client bus closes. */
    ~FakeNetworkManager();

    /** Start serving on a thread and connect the client bus. Return false if setup fails. */
    [[nodiscard]]
    bool start();

    /** Stop serving and join the thread. Calling it again does nothing. */
    void stop();

    /** The client end, as hopd would use the system bus. */
    [[nodiscard]]
    sd_bus* bus() const noexcept {
        return m_client.get();
    }

  private:
    /** Set up the server bus and run its loop until stop(). Runs on the thread. */
    void serve(int fd, std::promise<int>& ready);

    /** Answer one method call. */
    static int on_call(sd_bus_message* call, void* userdata, sd_bus_error* error);

    /** Reply to GetDevices with the device paths. */
    int list_devices(sd_bus_message* call) const;

    /** Reply to Properties.Get for the device at the given path. */
    int read_property(sd_bus_message* call, std::string_view path) const;

    // The peer never authenticates once the fake stops, so closing must not wait to flush.
    systemd::Handle<sd_bus*, sd_bus_close_unref> m_client;
    std::thread m_thread;
    int m_stop_fd = -1;
};

} // namespace hop::daemon::wifi::fake

#endif // HOP_DAEMON_TESTS_WIFI_FAKE_NETWORK_MANAGER_HPP
