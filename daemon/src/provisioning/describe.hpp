#ifndef HOP_DAEMON_SRC_PROVISIONING_DESCRIBE_HPP
#define HOP_DAEMON_SRC_PROVISIONING_DESCRIBE_HPP

#include "hop/provisioning/message_codec.hpp"
#include "provisioning/state.hpp"
#include <string>

namespace hop::daemon::provisioning {

/** Describe a state for logs, such as "Failed 42 AuthenticationFailed". */
[[nodiscard]]
std::string describe(const State& state);

/** Describe a reply by type, attempt ID and any stage or outcome. */
[[nodiscard]]
std::string describe(const hop::provisioning::Reply& reply);

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_DESCRIBE_HPP
