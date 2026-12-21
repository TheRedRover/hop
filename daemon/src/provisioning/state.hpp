#ifndef HOP_DAEMON_SRC_PROVISIONING_STATE_HPP
#define HOP_DAEMON_SRC_PROVISIONING_STATE_HPP

#include "hop/provisioning/attempt_id.hpp"
#include "hop/provisioning/result_code.hpp"
#include <variant>

namespace hop::daemon::provisioning {

/** No attempt has been recorded. */
struct IdleState {
    /** All idle states represent the absence of an attempt. */
    bool operator==(const IdleState&) const = default;
};

/** The latest attempt failed. The next Configure must use a different ID. */
struct FailedState {
    hop::provisioning::AttemptId id;
    hop::provisioning::ResultCode code;

    /** Compare both the attempt ID and the reason it failed. */
    bool operator==(const FailedState&) const = default;
};

/** Wi-Fi is connecting for the accepted attempt. */
struct StartingState {
    hop::provisioning::AttemptId id;

    /** Check whether the same attempt is connecting. */
    bool operator==(const StartingState&) const = default;
};

/** The Wi-Fi connection succeeded. The configurator has yet to acknowledge it. */
struct ConfiguredState {
    hop::provisioning::AttemptId id;

    /** Check whether the same attempt awaits acknowledgement. */
    bool operator==(const ConfiguredState&) const = default;
};

/** The configurator acknowledged success. The service can now mark setup complete. */
struct CompletedState {
    hop::provisioning::AttemptId id;

    /** Compare the acknowledged attempt IDs. */
    bool operator==(const CompletedState&) const = default;
};

/** Only the current process remembers attempts. Credentials never enter the machine. */
using State = std::variant<IdleState, FailedState, StartingState, ConfiguredState, CompletedState>;

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_STATE_HPP
