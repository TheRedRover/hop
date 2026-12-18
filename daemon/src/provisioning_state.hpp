#ifndef HOP_DAEMON_SRC_PROVISIONING_STATE_HPP
#define HOP_DAEMON_SRC_PROVISIONING_STATE_HPP

#include "hop/provisioning/message_codec.hpp"
#include <optional>

namespace hop::daemon {

/** Phase of an unfinished HOP provisioning attempt. */
enum class AttemptPhase {
    /** The request was accepted and Wi-Fi activation has yet to be requested. */
    Accepted,
    /** The daemon is about to request Wi-Fi activation or is awaiting its outcome. */
    Starting,
};

/** Track an unfinished attempt without storing its credentials. */
struct ActiveAttempt {
    provisioning::AttemptId id;
    AttemptPhase phase;
};

/** Current attempt and most recent completed result. */
struct ProvisioningState {
    std::optional<ActiveAttempt> active_attempt;
    std::optional<provisioning::Result> latest_result;
};

} // namespace hop::daemon

#endif // HOP_DAEMON_SRC_PROVISIONING_STATE_HPP
