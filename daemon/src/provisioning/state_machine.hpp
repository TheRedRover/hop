#ifndef HOP_DAEMON_SRC_PROVISIONING_STATE_MACHINE_HPP
#define HOP_DAEMON_SRC_PROVISIONING_STATE_MACHINE_HPP

#include "hop/provisioning/codes.hpp"
#include "hop/provisioning/messages.hpp"
#include <optional>
#include <string>
#include <variant>

namespace hop::daemon::provisioning {

/** No attempt has been made since hopd started. */
struct IdleState {
    bool operator==(const IdleState&) const = default;
};

/** The latest attempt failed. The next Configure must use another attempt ID. */
struct FailedState {
    hop::provisioning::AttemptId id;    ///< The failed attempt.
    hop::provisioning::ResultCode code; ///< Why it failed.

    bool operator==(const FailedState&) const = default;
};

/** Wi-Fi is connecting for the accepted attempt. */
struct StartingState {
    hop::provisioning::AttemptId id; ///< The running attempt.

    bool operator==(const StartingState&) const = default;
};

/** Wi-Fi connected. The configurator has yet to acknowledge the result. */
struct ConfiguredState {
    hop::provisioning::AttemptId id; ///< The successful attempt.

    bool operator==(const ConfiguredState&) const = default;
};

/**
 * Where provisioning stands. It lives only in memory, so hopd starts Idle again after a restart.
 * It holds attempt IDs and result codes, never Wi-Fi credentials.
 */
using State = std::variant<IdleState, FailedState, StartingState, ConfiguredState>;

/** Describe a state for logs, such as "Failed 42 Timeout". */
[[nodiscard]]
std::string to_string(const State& state);

/** Work the caller starts after sending the reply. */
enum class Effect {
    None,          ///< Nothing more.
    StartWifi,     ///< Connect to Wi-Fi.
    CompleteSetup, ///< Close setup.
};

/** What the caller does after a handler: send the reply, if any, then do the effect. */
struct Decision {
    std::optional<hop::provisioning::Reply> reply; ///< Reply to send.
    Effect effect = Effect::None;                  ///< Work to do last.

    bool operator==(const Decision&) const = default;
};

/** The part of Configure that the state machine needs. The credentials stay outside. */
struct ConfigureRequest {
    hop::provisioning::AttemptId id; ///< Requested attempt.
    bool credentials_valid;          ///< Validation result.
};

/**
 * The rules of provisioning, without I/O.
 *
 * Each handler moves to the next state itself and tells the caller what to do: which reply to
 * send and which effect to start. The caller does it and reports the Wi-Fi outcome back, so the
 * rules can be tested without Wi-Fi, Bluetooth or timers.
 */
class StateMachine {
  public:
    /** Start in the given state. hopd always starts Idle, and tests start anywhere. */
    explicit StateMachine(State initial = IdleState{}) noexcept;

    /** Return the current state. */
    [[nodiscard]]
    const State& state() const noexcept;

    /** Enter Starting and ask to start Wi-Fi, or reject the attempt with an error. */
    [[nodiscard]]
    Decision on_configure(const ConfigureRequest& request);

    /**
     * Ask to close setup if the acknowledgement matches the successful attempt, else ignore it.
     * hopd stops after closing setup, so the state stays Configured.
     */
    [[nodiscard]]
    Decision on_acknowledge(hop::provisioning::AttemptId id) const;

    /**
     * Record the Wi-Fi outcome of the running attempt, and ignore any other.
     *
     * @param id The attempt that Wi-Fi was started for.
     * @param failure Why Wi-Fi failed, or std::nullopt on success.
     * @return The Result reply after entering Failed or Configured, or nothing.
     */
    [[nodiscard]]
    Decision on_wifi_finished(hop::provisioning::AttemptId id,
                              std::optional<hop::provisioning::ResultCode> failure);

    /** Report the progress or result of the given attempt. */
    [[nodiscard]]
    hop::provisioning::Reply on_get_result(hop::provisioning::AttemptId id) const;

  private:
    /**
     * Enter Starting, or reject the attempt. Invalid credentials are reported first, so the
     * configurator learns what to fix even if it also reused an ID.
     *
     * @param request The attempt ID and whether its credentials are valid.
     * @param failed_id The attempt that failed last, if any. Its ID cannot be used again.
     * @return Accepted with StartWifi, or an error reply.
     */
    Decision start_attempt(const ConfigureRequest& request,
                           std::optional<hop::provisioning::AttemptId> failed_id);

    State m_state;
};

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_STATE_MACHINE_HPP
