#ifndef HOP_DAEMON_SRC_PROVISIONING_STATE_MACHINE_HPP
#define HOP_DAEMON_SRC_PROVISIONING_STATE_MACHINE_HPP

#include "hop/provisioning/message_codec.hpp"
#include "provisioning/state.hpp"
#include <optional>

namespace hop::daemon::provisioning {

/** Work the controller performs after sending any reply. */
enum class Effect { None, StartWifi, CompleteSetup };

/** The controller applies the state change, reply and effect in that order when present. */
struct Transition {
    std::optional<State> next_state;
    std::optional<hop::provisioning::Reply> reply;
    Effect effect = Effect::None;

    /** Compare the destination, reply and effect. */
    bool operator==(const Transition&) const = default;
};

/** Only the attempt ID and the validation result enter the state machine. */
struct ConfigureRequest {
    hop::provisioning::AttemptId id;
    bool credentials_valid;
};

/** Decide transitions without I/O. Only enter() changes the current state. */
class StateMachine {
  public:
    /** Start in the supplied state, or Idle if no attempt has been made. */
    explicit StateMachine(State initial = IdleState{}) noexcept;

    /** Return the current in-memory state. */
    [[nodiscard]]
    const State& state() const noexcept;

    /** Return a rejection or an acceptance with a request to start Wi-Fi. */
    [[nodiscard]]
    Transition on_configure(const ConfigureRequest& request) const;

    /** Choose a single progress, result or error reply without changing state. */
    [[nodiscard]]
    hop::provisioning::Reply on_get_result(hop::provisioning::AttemptId id) const;

    /** Request completion only when the acknowledgement matches the successful attempt. */
    [[nodiscard]]
    Transition on_acknowledge(hop::provisioning::AttemptId id) const;

    /**
     * Return a transition only for the attempt currently in Starting.
     *
     * @param id Attempt associated with the asynchronous Wi-Fi result.
     * @param failure std::nullopt on success.
     */
    [[nodiscard]]
    Transition on_wifi_finished(hop::provisioning::AttemptId id,
                                std::optional<hop::provisioning::ResultCode> failure) const;

    /** Replace the current state without executing any effects. */
    void enter(State next) noexcept;

  private:
    State m_state;
};

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_STATE_MACHINE_HPP
