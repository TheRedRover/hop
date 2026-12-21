#ifndef HOP_DAEMON_SRC_WIFI_DEVICE_LOOKUP_HPP
#define HOP_DAEMON_SRC_WIFI_DEVICE_LOOKUP_HPP

#include <string>
#include <systemd/sd-bus.h>

namespace hop::daemon::wifi {

/**
 * Find the only Wi-Fi device in NetworkManager. The lookup blocks on D-Bus, so call this before
 * the event loop runs.
 *
 * @param device Receives the object path of the device.
 * @return 0, or a negative errno-style value: -ENODEV without a Wi-Fi device or -ENOTUNIQ with
 *         more than one.
 */
[[nodiscard]]
int find_wifi_device(sd_bus* bus, std::string& device);

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_DEVICE_LOOKUP_HPP
