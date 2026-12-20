#ifndef HOP_DAEMON_SRC_PROVISIONING_STATE_HPP
#define HOP_DAEMON_SRC_PROVISIONING_STATE_HPP

#include "hop/provisioning/attempt_id.hpp"
#include "hop/provisioning/result_code.hpp"
#include "wifi/activation_id.hpp"
#include <variant>

namespace hop::daemon::provisioning {

/** No attempt has been recorded. */
struct IdleState {
    bool operator==(const IdleState&) const = default;
};

/** The latest attempt failed. Its ID cannot be reused. */
struct FailedState {
    hop::provisioning::AttemptId id;
    hop::provisioning::ResultCode code;

    bool operator==(const FailedState&) const = default;
};

/** An attempt was accepted. The Wi-Fi connection with this profile UUID may be in progress. */
struct StartingState {
    wifi::ActivationId activation;

    bool operator==(const StartingState&) const = default;
};

/** A failed attempt whose candidate must be removed before its result is published. */
struct CleanupState {
    wifi::ActivationId activation;
    hop::provisioning::ResultCode code;

    bool operator==(const CleanupState&) const = default;
};

/** The Wi-Fi connection succeeded. The configurator has yet to acknowledge it. */
struct ConfiguredState {
    hop::provisioning::AttemptId id;

    bool operator==(const ConfiguredState&) const = default;
};

/** The configurator acknowledged success. Setup stays closed on later boots. */
struct CompletedState {
    hop::provisioning::AttemptId id;

    bool operator==(const CompletedState&) const = default;
};

/** The durable provisioning state. It never contains credentials. */
using State = std::variant<IdleState, FailedState, StartingState, CleanupState, ConfiguredState,
                           CompletedState>;

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_STATE_HPP
