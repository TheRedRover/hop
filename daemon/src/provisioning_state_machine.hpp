#ifndef HOP_DAEMON_SRC_PROVISIONING_STATE_MACHINE_HPP
#define HOP_DAEMON_SRC_PROVISIONING_STATE_MACHINE_HPP

#include "hop/provisioning/message_codec.hpp"
#include "provisioning_state.hpp"
#include <cstdint>
#include <optional>
#include <variant>

namespace hop::daemon {

/** Reason why a configuration request was rejected. */
enum class Rejection : std::uint64_t {
    InvalidCredentials = 1,
    AttemptActive = 2,
    AttemptAlreadyCompleted = 3,
    ConfigurationClosed = 4,
};

/** Apply provisioning transitions and retain the most recent completed result. */
class ProvisioningStateMachine {
    using Accepted = provisioning::Accepted;
    using Configure = provisioning::Configure;
    using GetResult = provisioning::GetResult;
    using Result = provisioning::Result;

  public:
    /** Protocol confirmation or reason for rejecting a Configure request. */
    using Outcome = std::variant<Accepted, Rejection>;

    /**
     * Record a valid Configure request as a new attempt in the Accepted phase.
     *
     * @param request Configuration from the authenticated session.
     * @return An Accepted reply with the request ID, or a Rejection reason.
     */
    [[nodiscard]]
    Outcome accept_attempt(const Configure& request);

    /**
     * Move the attempt to Starting before the daemon calls the Wi-Fi adapter.
     *
     * @param attempt_id ID of the accepted attempt.
     * @return True if the ID matched and the phase changed from Accepted to Starting.
     */
    [[nodiscard]]
    bool start_attempt(provisioning::AttemptId attempt_id) noexcept;

    /**
     * Save the Wi-Fi result and clear the active attempt.
     *
     * @param outcome Wi-Fi result carrying the active attempt ID.
     * @return True if the ID matched an attempt in Starting and the result was saved.
     */
    [[nodiscard]]
    bool finish_attempt(Result outcome) noexcept;

    /**
     * Retrieve the latest completed result by attempt ID.
     *
     * @param query Request from the authenticated session.
     * @return A copy of the matching result, or std::nullopt.
     */
    [[nodiscard]]
    std::optional<Result> get_result(GetResult query) const noexcept;

  private:
    ProvisioningState m_state;
};

} // namespace hop::daemon

#endif // HOP_DAEMON_SRC_PROVISIONING_STATE_MACHINE_HPP
