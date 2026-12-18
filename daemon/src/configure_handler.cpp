#include "configure_handler.hpp"
#include <utility>

namespace hop {

std::optional<ConfigureHandler::Accepted> ConfigureHandler::handle_configure(Configure request) {
    if (m_active_request || !request.is_valid()) {
        return std::nullopt;
    }

    const auto attempt_id = request.attempt_id;
    if (m_latest_result &&
        (!m_latest_result->error_code || m_latest_result->attempt_id == attempt_id)) {
        return std::nullopt;
    }

    m_active_request.emplace(std::move(request));
    return Accepted{attempt_id};
}

bool ConfigureHandler::finish_attempt(Result outcome) noexcept {
    if (!m_active_request || m_active_request->attempt_id != outcome.attempt_id) {
        return false;
    }

    m_latest_result = outcome;
    m_active_request.reset();
    return true;
}

std::optional<ConfigureHandler::Result>
ConfigureHandler::get_result(GetResult query) const noexcept {
    if (!m_latest_result || m_latest_result->attempt_id != query.attempt_id) {
        return std::nullopt;
    }

    return m_latest_result;
}

} // namespace hop
