#ifndef HOP_DAEMON_SRC_WIFI_PROFILE_CLEANUP_HPP
#define HOP_DAEMON_SRC_WIFI_PROFILE_CLEANUP_HPP

#include <systemd/sd-bus.h>

namespace hop::daemon::wifi {

/**
 * Delete the unsaved profiles that hopd created. They remain only when an earlier run stopped
 * during an attempt, and one stuck in NEED_AUTH keeps the device off its previous network.
 * Saved profiles are never touched. The calls block on D-Bus, so run this before the event loop.
 *
 * @return 0, or a negative errno-style value if the profiles cannot be listed. A profile that
 *         cannot be read or deleted is logged and skipped.
 */
[[nodiscard]]
int delete_stale_profiles(sd_bus* bus);

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_PROFILE_CLEANUP_HPP
