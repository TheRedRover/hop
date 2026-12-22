#ifndef HOP_DAEMON_SRC_WIFI_DEVICE_LOOKUP_HPP
#define HOP_DAEMON_SRC_WIFI_DEVICE_LOOKUP_HPP

#include <string>
#include <systemd/sd-bus.h>

namespace hop::daemon::wifi {

/**
 * Find the only Wi-Fi device in NetworkManager. The lookup blocks on D-Bus, so call it before
 * the event loop runs.
 *
 * @param bus The system bus.
 * @param device Receives the device's object path.
 * @return 0, or a negative errno-style value: -ENODEV without a Wi-Fi device, -ENOTUNIQ with
 *         more than one, or the error of a failed D-Bus call.
 */
[[nodiscard]]
int find_wifi_device(sd_bus* bus, std::string& device);

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_DEVICE_LOOKUP_HPP
