#ifndef HOP_DAEMON_SRC_PROVISIONING_STATE_MACHINE_HPP
#define HOP_DAEMON_SRC_PROVISIONING_STATE_MACHINE_HPP

#include "hop/provisioning/message_codec.hpp"
#include "provisioning/state.hpp"
#include "wifi/activation_id.hpp"
#include <optional>
#include <variant>
#include <vector>

namespace hop::daemon::provisioning {

// -----------------------------------------------------------------------------
// Actions
//
// The machine never touches storage, Wi-Fi or BLE. It answers each event with actions:
// plain values that describe what should happen. The controller executes them.
// -----------------------------------------------------------------------------

/** Send a message to the configurator over the current session. Dropped if it has closed. */
struct SendToConfigurator {
    hop::provisioning::Reply message;

    bool operator==(const SendToConfigurator&) const = default;
};

/** Hand the credentials of the current Configure request to the adapter and connect to Wi-Fi. */
struct StartWifi {
    wifi::ActivationId activation;

    bool operator==(const StartWifi&) const = default;
};

/** Ask the adapter how a Wi-Fi connection interrupted by a daemon restart ended. */
struct FindWifiOutcome {
    wifi::ActivationId activation;
    std::optional<hop::provisioning::ResultCode> cleanup = {};

    bool operator==(const FindWifiOutcome&) const = default;
};

/** Stop because setup is done. The daemon then exits with a success status. */
struct FinishWithSuccess {
    bool operator==(const FinishWithSuccess&) const = default;
};

/** Stop after a fatal error. The daemon then exits with a failure status. */
struct FinishWithFailure {
    bool operator==(const FinishWithFailure&) const = default;
};

using Action = std::variant<SendToConfigurator, StartWifi, FindWifiOutcome, FinishWithSuccess,
                            FinishWithFailure>;

/** Executed in order. Nothing runs after a FinishWith* action because the daemon stops. */
using Actions = std::vector<Action>;

/** The machine's answer to an event that may change the state. */
struct Transition {
    /** The state to save and enter. Empty means the state stays and nothing is saved. */
    std::optional<State> next_state;
    /** Executed once next_state is saved, or at once if there is no next_state. */
    Actions actions;
    /** Executed instead of actions if next_state cannot be saved. */
    Actions if_save_fails;

    bool operator==(const Transition&) const = default;
};

// -----------------------------------------------------------------------------
// Events
// -----------------------------------------------------------------------------

/** A Configure request as the machine sees it: without credentials, only their validity. */
struct ConfigureRequest {
    /** The configurator's attempt ID and a new profile UUID for this attempt. */
    wifi::ActivationId activation;
    bool credentials_valid;
};

// -----------------------------------------------------------------------------
// Machine
// -----------------------------------------------------------------------------

/**
 * Decide transitions without I/O. Only enter() changes the current state, after the
 * controller saves it. A read-only event returns actions directly.
 */
class StateMachine {
  public:
    /** Restore the machine from the state loaded at boot. */
    explicit StateMachine(State saved) noexcept;

    [[nodiscard]]
    const State& state() const noexcept;

    /** Recover an interrupted connection or resume a pending deletion after boot. */
    [[nodiscard]]
    Actions on_startup() const;

    /** Start a new attempt or reject the request. */
    [[nodiscard]]
    Transition on_configure(const ConfigureRequest& request) const;

    /** Report the progress or result of an attempt. */
    [[nodiscard]]
    Actions on_get_result(hop::provisioning::AttemptId id) const;

    /** Close setup once the configurator confirms a successful result. */
    [[nodiscard]]
    Transition on_acknowledge(hop::provisioning::AttemptId id) const;

    /**
     * Record how a Wi-Fi connection ended. Ignores connections other than the current one.
     *
     * @param failure std::nullopt on success.
     */
    [[nodiscard]]
    Transition on_wifi_finished(const wifi::ActivationId& activation,
                                std::optional<hop::provisioning::ResultCode> failure) const;

    /** Save the original failure before asking NetworkManager to delete the candidate. */
    [[nodiscard]]
    Transition on_cleanup_started(const wifi::ActivationId& activation,
                                  hop::provisioning::ResultCode code) const;

    /** Stop for recovery if the current operation has no reliable outcome. */
    [[nodiscard]]
    Transition on_wifi_unresolved(const wifi::ActivationId& activation) const;

    /** Switch to a state the controller has just saved. */
    void enter(State saved) noexcept;

  private:
    State m_state;
};

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_STATE_MACHINE_HPP
