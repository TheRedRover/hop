#ifndef HOP_LIB_INCLUDE_HOP_LOG_LOG_HPP
#define HOP_LIB_INCLUDE_HOP_LOG_LOG_HPP

#include <optional>
#include <string_view>
#include <syslog.h>

namespace hop::log {

/**
 * Log to the journal under systemd and to stderr otherwise, prefixed with the program name.
 *
 * Messages less severe than the level in HOP_LOG_LEVEL are dropped. The level is read once
 * and defaults to info, so LOG_DEBUG messages appear only with HOP_LOG_LEVEL=debug.
 *
 * @param priority A syslog priority such as LOG_DEBUG, LOG_INFO or LOG_ERR.
 * @param detail Appended to message, for example an error description.
 */
void message(int priority, std::string_view message, std::string_view detail = {});

/** Log a failed operation with the description of its negative errno value. */
void failure(std::string_view operation, int error);

/**
 * Map a level name to its syslog priority.
 *
 * @param name One of debug, info, notice, warning and err.
 * @return The priority, or std::nullopt for any other name.
 */
[[nodiscard]]
std::optional<int> parse_level(std::string_view name) noexcept;

} // namespace hop::log

#endif // HOP_LIB_INCLUDE_HOP_LOG_LOG_HPP
