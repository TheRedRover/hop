#ifndef HOP_DAEMON_SRC_WIFI_PROFILE_CLEANUP_HPP
#define HOP_DAEMON_SRC_WIFI_PROFILE_CLEANUP_HPP

#include <systemd/sd-bus.h>

namespace hop::daemon::wifi {

/**
 * Delete unsaved profiles that hopd created, left behind when an earlier process stopped during
 * an attempt. A stuck candidate can keep the device from its previous network. The cleanup blocks
 * on D-Bus, so call it before the event loop runs and never while an attempt is active.
 *
 * @return 0, or a negative errno if the profiles cannot be listed. Other errors are logged.
 */
[[nodiscard]]
int delete_stale_candidates(sd_bus* bus);

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_PROFILE_CLEANUP_HPP
