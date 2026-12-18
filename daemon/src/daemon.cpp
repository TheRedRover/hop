#include "daemon.hpp"
#include <cstdint>
#include <utility>
#include <variant>

namespace hop::daemon {

using provisioning::Accepted;
using provisioning::Configure;
using provisioning::Error;
using provisioning::GetResult;
using provisioning::Result;

Daemon::Daemon(std::unique_ptr<WifiActivation> wifi) noexcept : m_wifi(std::move(wifi)) {}

void Daemon::process_configure(Configure request, const std::shared_ptr<ReplyQueue>& replies) {
    if (!m_wifi || !replies) {
        return;
    }

    const auto outcome = m_provisioning.accept_attempt(request);
    if (const auto* rejection = std::get_if<Rejection>(&outcome)) {
        replies->enqueue(Error{request.attempt_id, static_cast<std::uint64_t>(*rejection)});
        return;
    }

    const auto accepted = std::get<Accepted>(outcome);
    replies->enqueue(accepted);
    if (!m_provisioning.start_attempt(accepted.attempt_id)) {
        return;
    }

    m_wifi->start(accepted.attempt_id, std::move(request.credentials),
                  [this, connection = std::weak_ptr<ReplyQueue>{replies}](Result result) {
                      if (!m_provisioning.finish_attempt(result)) {
                          return;
                      }

                      if (const auto queue = connection.lock()) {
                          queue->enqueue(result);
                      }
                  });
}

void Daemon::process_get_result(GetResult query, ReplyQueue& replies) const {
    if (const auto outcome = m_provisioning.get_result(query)) {
        replies.enqueue(*outcome);
    }
}

} // namespace hop::daemon
