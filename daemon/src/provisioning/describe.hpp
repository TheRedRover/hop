#ifndef HOP_DAEMON_SRC_PROVISIONING_DESCRIBE_HPP
#define HOP_DAEMON_SRC_PROVISIONING_DESCRIBE_HPP

#include "provisioning/state.hpp"
#include <string>

namespace hop::daemon::provisioning {

/** Describe a state for logs, such as "Failed 42 AuthenticationFailed". */
[[nodiscard]]
std::string describe(const State& state);

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_DESCRIBE_HPP
