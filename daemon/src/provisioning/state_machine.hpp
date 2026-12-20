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
    hop::provisioning::Message message;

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
 * Provisioning decisions without I/O.
 *
 * The path through the states is a straight line with one retry loop:
 *
 *               Configure(new ID)          Wi-Fi OK             Acknowledge
 *     Idle ─────────────────────► Starting ─────────► Configured ──────────► Completed
 *                                  │  ▲
 *                      Wi-Fi error │  │ Configure(new ID)
 *                                  ▼  │
 *                                 Failed
 *
 * The machine has four rules. The first three change the state and save it before their
 * actions are executed:
 *
 *   rule            transition                     actions                 if the save fails
 *   start_attempt   Idle/Failed -> Starting        Accepted, start Wi-Fi   Error 5
 *   record_outcome  Starting -> Configured/Failed  Result                  finish with failure
 *   close_setup     Configured -> Completed        finish with success     Error 5
 *   find_outcome    after boot in Starting         find Wi-Fi outcome      (nothing is saved)
 *
 * What each event does in each state. Anything other than a rule keeps the state:
 *
 *   state       Configure(id)            GetResult(id)            Acknowledge(id)  Wi-Fi done
 *   Idle        start_attempt | Error 1  Error 6                  ignore           ignore
 *   Failed      start_attempt | Error 1  own ID: Result(failure)  ignore           ignore
 *               or Error 3 (same ID)     else Error 6
 *   Starting    Error 2                  own ID: Progress         ignore           same activation:
 *                                        else Error 6                              record_outcome
 *   Configured  Error 4                  own ID: Result(success)  own ID:          ignore
 *                                        else Error 6             close_setup
 *   Completed   Error 4                  Error 4                  ignore           ignore
 *
 * Error codes: 1 invalid credentials, 2 attempt active, 3 attempt already completed,
 * 4 configuration closed, 5 storage write failed, 6 unknown attempt.
 *
 * The current state is always the one last saved. Handlers only read it and return an answer:
 * a Transition if the event can change the state, plain Actions if it never can. The
 * controller saves the new state and calls enter() before it executes the actions.
 */
class StateMachine {
  public:
    /** Restore the machine from the state loaded at boot. */
    explicit StateMachine(State saved) noexcept;

    [[nodiscard]]
    const State& state() const noexcept;

    /** Run once after boot: in Starting, find how the interrupted Wi-Fi connection ended. */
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

    /** Switch to a state the controller has just saved. */
    void enter(State saved) noexcept;

  private:
    State m_state;
};

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_STATE_MACHINE_HPP
