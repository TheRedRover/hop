#ifndef HOP_DAEMON_SRC_SYSTEMD_OBJECT_PATHS_HPP
#define HOP_DAEMON_SRC_SYSTEMD_OBJECT_PATHS_HPP

#include <string>
#include <systemd/sd-bus.h>
#include <vector>

namespace hop::daemon::systemd {

/**
 * Read an array of object paths, ao, such as a list that NetworkManager returns.
 *
 * @param message A message positioned at the array.
 * @param paths Receives the paths in order.
 * @return 0, or a negative errno-style value for a malformed message.
 */
[[nodiscard]]
int read_object_paths(sd_bus_message* message, std::vector<std::string>& paths);

} // namespace hop::daemon::systemd

#endif // HOP_DAEMON_SRC_SYSTEMD_OBJECT_PATHS_HPP
