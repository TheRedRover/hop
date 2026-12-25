#ifndef HOP_LIB_INCLUDE_HOP_CONFIGURATOR_QUEUE_HPP
#define HOP_LIB_INCLUDE_HOP_CONFIGURATOR_QUEUE_HPP

#include "hop/configurator/attempt.hpp"
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <stop_token>
#include <thread>
#include <vector>

namespace hop::configurator {

/**
 * Receive the progress of queued attempts. Each attempt is named by the number that push()
 * returned. Both handlers must be set. They are called from the worker threads and from
 * cancel_all(), possibly together, so they must be thread-safe.
 */
struct QueueHandlers {
    std::function<void(std::size_t attempt, AttemptStage stage)> on_stage; ///< A stage began.

    std::function<void(std::size_t attempt, const AttemptOutcome& outcome)>
        on_outcome; ///< An attempt ended.
};

/**
 * A fixed number of worker threads that take attempts from a queue, one at a time each. Every
 * pushed attempt gets exactly one outcome, so the user interface can add devices and retry them
 * while others run.
 */
class AttemptQueue {
  public:
    /** Start `parallel` workers, at least one, that wait for attempts. */
    AttemptQueue(std::size_t parallel, QueueHandlers handlers, AttemptLimits limits = {});

    /**
     * Cancel every attempt and wait for the workers, so that no handler runs afterwards. An
     * attempt that a handler pushes meanwhile ends as cancelled too. Never destroy the queue
     * from a handler, because a worker cannot wait for itself.
     */
    ~AttemptQueue();

    AttemptQueue(const AttemptQueue&)            = delete;
    AttemptQueue& operator=(const AttemptQueue&) = delete;

    /** Queue an attempt and return its number. The queue keeps a copy of the credentials until
     * the attempt ends. */
    std::size_t push(Connect connect, const hop::wifi::WifiCredentials& credentials);

    /** Stop the running attempts and end the waiting ones as Unreachable with -ECANCELED.
     * Attempts pushed afterwards run as usual. */
    void cancel_all();

  private:
    /** One queued attempt. */
    struct Task {
        std::size_t number;                     ///< What the handlers call it.
        Connect connect;                        ///< Opens its links.
        hop::wifi::WifiCredentials credentials; ///< The network to join.
    };

    /** Run queued attempts until the worker is told to stop. */
    void work(std::stop_token stop);

    QueueHandlers m_handlers;
    AttemptLimits m_limits;
    std::mutex m_mutex; // Guards everything below it except the workers.
    std::condition_variable_any m_pushed;
    std::deque<Task> m_waiting;
    std::size_t m_next_number = 0;
    std::stop_source m_cancel; // Stops the attempts that started before cancel_all().
    std::vector<std::jthread> m_workers;
};

} // namespace hop::configurator

#endif // HOP_LIB_INCLUDE_HOP_CONFIGURATOR_QUEUE_HPP
