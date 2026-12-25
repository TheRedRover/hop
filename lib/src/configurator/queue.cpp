#include "hop/configurator/queue.hpp"
#include <algorithm>
#include <cerrno>
#include <optional>
#include <utility>

namespace hop::configurator {

AttemptQueue::AttemptQueue(std::size_t parallel, QueueHandlers handlers, AttemptLimits limits)
    : m_handlers(std::move(handlers)), m_limits(limits) {
    const std::size_t count = std::max<std::size_t>(parallel, 1);
    m_workers.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        m_workers.emplace_back([this](std::stop_token stop) { work(std::move(stop)); });
    }
}

AttemptQueue::~AttemptQueue() {
    // Stop the workers from taking attempts first, so that a handler that pushes again cannot
    // keep them busy.
    for (std::jthread& worker : m_workers) {
        worker.request_stop();
    }

    cancel_all();
    m_workers.clear();

    // Nobody runs what the handlers pushed in the meantime, so end it as cancelled.
    cancel_all();
}

std::size_t AttemptQueue::push(Connect connect, const hop::wifi::WifiCredentials& credentials) {
    return enqueue(std::move(connect), credentials);
}

std::size_t AttemptQueue::push_check(Connect connect) {
    return enqueue(std::move(connect), std::nullopt);
}

std::size_t AttemptQueue::enqueue(Connect connect,
                                  std::optional<hop::wifi::WifiCredentials> credentials) {
    std::size_t number = 0;
    {
        const std::scoped_lock lock(m_mutex);
        number = m_next_number++;
        m_waiting.push_back({number, std::move(connect), std::move(credentials)});
    }

    m_pushed.notify_one();
    return number;
}

void AttemptQueue::cancel_all() {
    std::deque<Task> cancelled;
    {
        const std::scoped_lock lock(m_mutex);
        m_cancel.request_stop();
        m_cancel = std::stop_source{};
        cancelled.swap(m_waiting);
    }

    // Outside the lock, so that a handler may push again.
    for (const Task& task : cancelled) {
        m_handlers.on_outcome(task.number, Unreachable{-ECANCELED});
    }
}

void AttemptQueue::work(std::stop_token stop) {
    while (true) {
        std::optional<Task> task;
        std::stop_token cancel;
        {
            std::unique_lock lock(m_mutex);
            // A worker told to stop leaves even if attempts are waiting: the destructor ends
            // them as cancelled.
            m_pushed.wait(lock, stop, [this] { return !m_waiting.empty(); });
            if (stop.stop_requested()) {
                return;
            }

            // Taking the task and the token together means that cancel_all() either finds the
            // task still waiting or stops it through the token.
            task = std::move(m_waiting.front());
            m_waiting.pop_front();
            cancel = m_cancel.get_token();
        }

        const auto on_stage = [this, number = task->number](AttemptStage stage) {
            m_handlers.on_stage(number, stage);
        };

        const AttemptOutcome outcome =
            task->credentials.has_value()
                ? run_attempt(task->connect, *task->credentials, on_stage, cancel, m_limits)
                : check_status(task->connect, on_stage, cancel, m_limits);
        m_handlers.on_outcome(task->number, outcome);
    }
}

} // namespace hop::configurator
