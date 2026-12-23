#ifndef HOP_DAEMON_SRC_PROVISIONING_COMPLETION_FLAG_HPP
#define HOP_DAEMON_SRC_PROVISIONING_COMPLETION_FLAG_HPP

#include <string_view>

/**
 * The completion flag: an empty file whose presence means that setup finished, so hopd exits at
 * once on later boots instead of offering setup over BLE again. Deleting the file reopens setup.
 */
namespace hop::daemon::provisioning {

/** The name of the flag in the state directory. A literal, so data() is null-terminated. */
inline constexpr std::string_view COMPLETION_FLAG_NAME = "configured";

/**
 * Check whether setup finished earlier.
 *
 * @param directory The state directory.
 * @return 1 if the flag exists, 0 if it does not, -EINVAL if something other than a regular
 *         file has its name, or another negative errno, such as -ENOENT for a missing directory.
 */
[[nodiscard]]
int read_completion_flag(const char* directory);

/**
 * Record that setup finished. The flag reaches the disk before this returns, so a power cut
 * right after the acknowledgement cannot reopen setup.
 *
 * @param directory The state directory.
 * @return 0, -EEXIST if something already has the name of the flag, or another negative errno.
 */
[[nodiscard]]
int write_completion_flag(const char* directory);

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_COMPLETION_FLAG_HPP
