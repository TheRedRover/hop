#ifndef HOP_DAEMON_SRC_PROVISIONING_STATE_HPP
#define HOP_DAEMON_SRC_PROVISIONING_STATE_HPP

#include "hop/provisioning/attempt_id.hpp"
#include "hop/provisioning/result_code.hpp"
#include "wifi/activation_id.hpp"
#include <variant>

namespace hop::daemon {

/** No attempt has been recorded. */
struct IdleState {
    bool operator==(const IdleState&) const = default;
};

/** The latest attempt failed. Its ID cannot be reused. */
struct FailedState {
    provisioning::AttemptId id;
    provisioning::ResultCode code;

    bool operator==(const FailedState&) const = default;
};

/** An attempt was accepted. The Wi-Fi connection with this profile UUID may be in progress. */
struct StartingState {
    ActivationId activation;

    bool operator==(const StartingState&) const = default;
};

/** The Wi-Fi connection succeeded. The configurator has yet to acknowledge it. */
struct ConfiguredState {
    provisioning::AttemptId id;

    bool operator==(const ConfiguredState&) const = default;
};

/** The configurator acknowledged success. Setup stays closed on later boots. */
struct CompletedState {
    provisioning::AttemptId id;

    bool operator==(const CompletedState&) const = default;
};

/** The durable provisioning state. It never contains credentials. */
using ProvisioningState =
    std::variant<IdleState, FailedState, StartingState, ConfiguredState, CompletedState>;

} // namespace hop::daemon

#endif // HOP_DAEMON_SRC_PROVISIONING_STATE_HPP
