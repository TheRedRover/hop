#ifndef HOP_DAEMON_SRC_CONFIGURE_HANDLER_HPP
#define HOP_DAEMON_SRC_CONFIGURE_HANDLER_HPP

#include "hop/provisioning/message_codec.hpp"
#include <optional>

namespace hop {

/** Track one active configuration and its latest completed result. */
class ConfigureHandler {
    using Accepted = provisioning::Accepted;
    using Configure = provisioning::Configure;
    using GetResult = provisioning::GetResult;
    using Result = provisioning::Result;

  public:
    /**
     * Store a request in the vacant attempt slot.
     *
     * @param request Configuration from the authenticated session.
     * @return The attempt confirmation, or std::nullopt if the request cannot be accepted.
     */
    [[nodiscard]]
    std::optional<Accepted> handle_configure(Configure request);

    /**
     * Record the outcome and release the active request's credentials.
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
    std::optional<Configure> m_active_request;
    std::optional<Result> m_latest_result;
};

} // namespace hop

#endif // HOP_DAEMON_SRC_CONFIGURE_HANDLER_HPP
