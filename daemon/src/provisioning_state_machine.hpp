#ifndef HOP_DAEMON_SRC_PROVISIONING_STATE_MACHINE_HPP
#define HOP_DAEMON_SRC_PROVISIONING_STATE_MACHINE_HPP

#include "hop/provisioning/message_codec.hpp"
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

/** Track one active configuration and its latest completed result. */
class ProvisioningStateMachine {
    using Accepted = provisioning::Accepted;
    using Configure = provisioning::Configure;
    using GetResult = provisioning::GetResult;
    using Result = provisioning::Result;

  public:
    /** Result of handling a Configure request. */
    using Outcome = std::variant<Accepted, Rejection>;

    /**
     * Validate a request and reserve an attempt ID.
     *
     * @param request Configuration from the authenticated session.
     * @return The attempt confirmation or its rejection reason.
     */
    [[nodiscard]]
    Outcome handle_configure(const Configure& request);

    /**
     * Record the outcome and release the active attempt slot.
     *
     * @param outcome Wi-Fi result carrying the active attempt ID.
     * @return True if the outcome matched the active attempt and was recorded.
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
    std::optional<provisioning::AttemptId> m_active_attempt;
    std::optional<Result> m_latest_result;
};

} // namespace hop::daemon

#endif // HOP_DAEMON_SRC_PROVISIONING_STATE_MACHINE_HPP
