#include "hop/configurator/queue.hpp"
#include "hop/provisioning/message_codec.hpp"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <gtest/gtest.h>
#include <map>
#include <mutex>
#include <optional>
#include <variant>
#include <vector>

namespace {

using namespace std::chrono_literals;
using hop::configurator::AttemptLimits;
using hop::configurator::AttemptOutcome;
using hop::configurator::AttemptQueue;
using hop::configurator::AttemptStage;
using hop::configurator::Connect;
using hop::configurator::Free;
using hop::configurator::QueueHandlers;
using hop::configurator::Transport;
using hop::configurator::Unreachable;
using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;

// One link each and no wait, so that an attempt ends as soon as its connect fails.
constexpr AttemptLimits LIMITS{20ms, 0};

// How long a test waits for the queue before it fails.
constexpr auto PATIENCE = 2s;

/** The error that a device's connect fails with, so that each outcome shows its device. */
int device_error(std::size_t device) {
    return -100 - static_cast<int>(device);
}

/** A link to a device that answers every request with Idle, as a free device does. */
class IdleLink final : public Transport {
  public:
    /** Answer the request. */
    int send_packet(std::span<const std::uint8_t> /*packet*/) override {
        ++m_answers;
        return 0;
    }

    /** Allow any request in one packet. */
    [[nodiscard]]
    std::size_t max_packet_size() const override {
        return hop::provisioning::MAX_REQUEST_SIZE;
    }

    /** Allow any reply in one packet. */
    [[nodiscard]]
    std::size_t max_receive_size() const override {
        return hop::provisioning::MAX_REPLY_SIZE;
    }

    /** Hand out an Idle for each request so far, or time out at once. */
    int receive_packet(std::span<std::uint8_t> buffer, std::chrono::milliseconds) override {
        if (m_answers == 0) {
            return -ETIMEDOUT;
        }

        --m_answers;
        return static_cast<int>(
            hop::provisioning::encode(hop::provisioning::Idle{}, buffer).value());
    }

  private:
    int m_answers = 0;
};

class QueueTest : public ::testing::Test {
  protected:
    void TearDown() override {
        release();
        queue.reset();
    }

    /** Start a queue that records what it reports. */
    void start(std::size_t parallel) {
        QueueHandlers handlers{
            [this](std::size_t attempt, AttemptStage stage) {
                const std::scoped_lock lock(m_mutex);
                stages[attempt].push_back(stage);
            },
            [this](std::size_t attempt, const AttemptOutcome& outcome) {
                bool again = false;
                {
                    const std::scoped_lock lock(m_mutex);
                    outcomes.emplace(attempt, outcome);
                    again           = push_again_once;
                    push_again_once = false;
                    m_changed.notify_all();
                }

                if (again) {
                    push(attempt);
                }
            },
        };

        m_queue = &queue.emplace(parallel, std::move(handlers), LIMITS);
    }

    /** Push a device whose connect runs hold() and then fails with the device's own error. */
    std::size_t push(std::size_t device) {
        const Connect connect = [this, device](std::stop_token,
                                               int& error) -> std::unique_ptr<Transport> {
            hold();
            error = device_error(device);
            return nullptr;
        };

        return m_queue->push(connect, CREDENTIALS);
    }

    /** Let every held connect go on. */
    void release() {
        const std::scoped_lock lock(m_mutex);
        m_released = true;
        m_changed.notify_all();
    }

    /** Wait until the queue has reported this many outcomes. */
    void wait_for_outcomes(std::size_t count) {
        std::unique_lock lock(m_mutex);
        m_changed.wait_for(lock, PATIENCE, [&] { return outcomes.size() >= count; });
    }

    /** Wait until this many connects have begun. */
    void wait_for_connects(std::size_t count) {
        std::unique_lock lock(m_mutex);
        m_changed.wait_for(lock, PATIENCE, [&] { return connects >= count; });
    }

    /** Return the error of an outcome, or nullopt if it did not end as Unreachable. */
    std::optional<int> unreachable_error(std::size_t attempt) {
        const std::scoped_lock lock(m_mutex);
        const auto found = outcomes.find(attempt);
        if (found == outcomes.end() || !std::holds_alternative<Unreachable>(found->second)) {
            return std::nullopt;
        }

        return std::get<Unreachable>(found->second).error;
    }

    const WifiCredentials CREDENTIALS{"hop-dev", "passphrase", PersonalSecurity::Wpa2Wpa3};

    std::map<std::size_t, std::vector<AttemptStage>> stages; ///< Stages, by attempt.
    std::map<std::size_t, AttemptOutcome> outcomes;          ///< Outcomes, by attempt.
    std::chrono::milliseconds hold_for{0}; ///< How long a connect waits to be let go.
    bool push_again_once     = false;      ///< Push the first attempt that ends once more.
    std::size_t connects     = 0;          ///< Every connect so far.
    std::size_t most_at_once = 0;          ///< The most connects that ran together.

  private:
    /** Wait until two connects have run together or release() is called, at most hold_for. */
    void hold() {
        std::unique_lock lock(m_mutex);
        ++connects;
        ++m_active;
        most_at_once = std::max(most_at_once, m_active);
        m_changed.notify_all();

        m_changed.wait_for(lock, hold_for, [this] { return most_at_once > 1 || m_released; });
        --m_active;
    }

    std::mutex m_mutex;
    std::condition_variable m_changed;
    std::size_t m_active = 0;
    bool m_released      = false;

    // The queue for the handlers, which still reach it while the destructor runs.
    AttemptQueue* m_queue = nullptr;

  protected:
    // Last, so that its workers stop before the members that the handlers use.
    std::optional<AttemptQueue> queue;
};

TEST_F(QueueTest, ReportsEveryAttemptUnderItsNumber) {
    start(2);

    for (std::size_t device = 0; device < 3; ++device) {
        EXPECT_EQ(push(device), device);
    }

    wait_for_outcomes(3);
    for (std::size_t device = 0; device < 3; ++device) {
        EXPECT_EQ(unreachable_error(device), device_error(device));
        EXPECT_EQ(stages[device], std::vector{AttemptStage::Connecting});
    }
}

TEST_F(QueueTest, NumbersChecksAlongWithAttempts) {
    start(1);
    const Connect connect = [](std::stop_token, int&) -> std::unique_ptr<Transport> {
        return std::make_unique<IdleLink>();
    };

    EXPECT_EQ(push(0), 0U);
    EXPECT_EQ(queue->push_check(connect), 1U);
    wait_for_outcomes(2);

    EXPECT_EQ(unreachable_error(0), device_error(0));
    ASSERT_TRUE(outcomes.contains(1));
    EXPECT_TRUE(std::holds_alternative<Free>(outcomes.at(1)));
}

TEST_F(QueueTest, RunsAttemptsInParallel) {
    start(2);
    hold_for = 1s;

    push(0);
    push(1);
    wait_for_outcomes(2);

    EXPECT_EQ(most_at_once, 2U);
}

TEST_F(QueueTest, RunsNoMoreAttemptsThanItHasWorkers) {
    start(1);
    hold_for = 100ms;

    push(0);
    push(1);
    push(2);
    wait_for_outcomes(3);

    EXPECT_EQ(most_at_once, 1U);
}

TEST_F(QueueTest, CountsZeroWorkersAsOne) {
    start(0);

    push(0);
    wait_for_outcomes(1);

    EXPECT_EQ(unreachable_error(0), device_error(0));
}

TEST_F(QueueTest, CancelsRunningAndWaitingAttempts) {
    start(1);
    hold_for = PATIENCE;

    push(0);
    push(1);
    push(2);
    wait_for_connects(1);
    queue->cancel_all();
    release();
    wait_for_outcomes(3);

    EXPECT_EQ(connects, 1U);
    for (std::size_t attempt = 0; attempt < 3; ++attempt) {
        EXPECT_EQ(unreachable_error(attempt), -ECANCELED);
    }
}

TEST_F(QueueTest, RunsAttemptsPushedAfterACancel) {
    start(1);
    queue->cancel_all();

    push(0);
    wait_for_outcomes(1);

    EXPECT_EQ(unreachable_error(0), device_error(0));
}

TEST_F(QueueTest, CancelsWaitingAttemptsWhenDestroyed) {
    start(1);
    hold_for = 100ms;

    push(0);
    push(1);
    wait_for_connects(1);
    queue.reset();

    EXPECT_EQ(connects, 1U);
    EXPECT_EQ(unreachable_error(0), -ECANCELED);
    EXPECT_EQ(unreachable_error(1), -ECANCELED);
}

TEST_F(QueueTest, CancelsAttemptsPushedWhileDestroyed) {
    start(1);
    hold_for = 100ms;

    push(0);
    push(1);
    wait_for_connects(1);
    push_again_once = true;
    queue.reset();

    EXPECT_EQ(connects, 1U);
    ASSERT_EQ(outcomes.size(), 3U);
    EXPECT_EQ(unreachable_error(2), -ECANCELED);
}

} // namespace
