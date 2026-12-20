#ifndef HOP_DAEMON_SRC_PROVISIONING_DESCRIBE_HPP
#define HOP_DAEMON_SRC_PROVISIONING_DESCRIBE_HPP

#include "provisioning/state.hpp"
#include "provisioning/state_machine.hpp"
#include <string>

namespace hop::daemon::provisioning {

/** Describe a state for logs, such as "Failed 42 AuthenticationFailed". */
[[nodiscard]]
std::string describe(const State& state);

/** Describe an action for logs, such as "send Accepted 42". */
[[nodiscard]]
std::string describe(const Action& action);

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_DESCRIBE_HPP
