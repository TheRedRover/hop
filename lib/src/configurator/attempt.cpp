#include "hop/configurator/attempt.hpp"
#include "hop/configurator/client.hpp"
#include "hop/detail/overloaded.hpp"
#include <algorithm>
#include <cerrno>
#include <optional>
#include <random>
#include <utility>

namespace hop::configurator {
namespace {

using hop::detail::Overloaded;
using hop::provisioning::Accepted;
using hop::provisioning::Acknowledge;
using hop::provisioning::AttemptId;
using hop::provisioning::Configure;
using hop::provisioning::Error;
using hop::provisioning::GetStatus;
using hop::provisioning::Idle;
using hop::provisioning::Progress;
using hop::provisioning::Reply;
using hop::provisioning::Result;

// How often a wait for a reply looks at the stop request.
constexpr std::chrono::milliseconds STOP_CHECK_INTERVAL{200};

/** Pick a random attempt ID. Each call draws from the system's entropy, so threads share nothing.
 */
AttemptId random_attempt_id() {
    std::random_device source;
    std::uniform_int_distribution<AttemptId> distribution;
    return distribution(source);
}

/** One run of an attempt, or of a status check if it has no request. It keeps the current link to
 * the device. */
class AttemptRun {
  public:
    /** Borrow everything for the length of the run. */
    AttemptRun(const Connect& connect, const std::optional<Configure>& request,
               const StageHandler& on_stage, std::stop_token stop, AttemptLimits limits)
        : m_connect(connect), m_request(request), m_on_stage(on_stage), m_stop(std::move(stop)),
          m_limits(limits) {}

    /** Run the attempt to its end. */
    AttemptOutcome run() {
        // Every link starts by asking what the device is doing, so a lost link only costs a new
        // one: the next pass picks up wherever the device has got to.
        for (int reconnects = 0;; ++reconnects) {
            m_on_stage(reconnects == 0 ? AttemptStage::Connecting : AttemptStage::Reconnecting);
            int error = connect();
            if (error == 0) {
                error = m_client->send(GetStatus{});
            }

            // One reply at a time until the outcome, or until the link is lost.
            while (error == 0) {
                const std::optional<Reply> reply =
                    receive_until(std::chrono::steady_clock::now() + m_limits.reply, error);
                if (!reply.has_value()) {
                    break;
                }

                std::optional<AttemptOutcome> outcome = process_reply(*reply, error);
                if (outcome.has_value()) {
                    return *outcome;
                }
            }

            if (m_stop.stop_requested()) {
                return Unreachable{-ECANCELED};
            }

            if (reconnects == m_limits.reconnects) {
                return Unreachable{error};
            }
        }
    }

  private:
    /** Replace the current link with a new one. Return 0 or the error. */
    int connect() {
        m_client.reset();
        if (m_stop.stop_requested()) {
            return -ECANCELED;
        }

        int error      = 0;
        auto transport = m_connect(m_stop, error);
        if (!transport) {
            return error;
        }

        m_client = std::make_unique<Client>(std::move(transport));
        return 0;
    }

    /** Process one reply: return the outcome if it ends the attempt, otherwise nullopt. Set error
     * if a request it calls for cannot be sent. */
    std::optional<AttemptOutcome> process_reply(const Reply& reply, int& error) {
        // By reply type. A reply may be about an attempt from an earlier run, which matters to an
        // attempt only when it failed. A check ends with the first reply that says where the
        // device stands.
        const Overloaded handle{
            [&](const Idle&) -> std::optional<AttemptOutcome> {
                if (!m_request.has_value()) {
                    return Free{};
                }

                error = m_client->send(*m_request);
                return std::nullopt;
            },
            [this](const Accepted&) { return follow_join(); },
            [this](const Progress&) { return follow_join(); },
            [&](const Result& result) -> std::optional<AttemptOutcome> {
                if (!result.error_code.has_value()) {
                    return acknowledge(result.attempt_id);
                }

                if (!m_request.has_value() || result.attempt_id == m_request->attempt_id) {
                    return Failed{*result.error_code};
                }

                // An earlier attempt failed, so the device is free for this one.
                error = m_client->send(*m_request);
                return std::nullopt;
            },
            [](const Error& rejection) -> std::optional<AttemptOutcome> {
                return Rejected{rejection.code};
            },
        };

        return std::visit(handle, reply);
    }

    /** Wait for a join to end, or end a check, which does not wait. */
    std::optional<AttemptOutcome> follow_join() {
        if (!m_request.has_value()) {
            return InProgress{};
        }

        m_on_stage(AttemptStage::Configuring);
        return std::nullopt;
    }

    /** Wait for the next reply until the deadline, looking at the stop request now and then. */
    std::optional<Reply> receive_until(std::chrono::steady_clock::time_point deadline, int& error) {
        while (true) {
            if (m_stop.stop_requested()) {
                error = -ECANCELED;
                return std::nullopt;
            }

            const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
                deadline - std::chrono::steady_clock::now());
            if (remaining.count() <= 0) {
                error = -ETIMEDOUT;
                return std::nullopt;
            }

            std::optional<Reply> reply =
                m_client->receive(std::min(remaining, STOP_CHECK_INTERVAL), error);
            if (reply.has_value() || error != -ETIMEDOUT) {
                return reply;
            }
        }
    }

    /** Tell the device that its success arrived, so that it closes setup, and give it time to
     * hang up. */
    Succeeded acknowledge(AttemptId id) {
        if (m_client->send(Acknowledge{id}) != 0) {
            return Succeeded{false};
        }

        // Anything the device still sends is of no interest. The wait ends when it hangs up, at
        // the deadline or on a stop.
        const auto deadline = std::chrono::steady_clock::now() + m_limits.hangup;
        int error           = 0;
        while (receive_until(deadline, error).has_value()) {
        }

        return Succeeded{true};
    }

    const Connect& m_connect;
    const std::optional<Configure>& m_request; // None for a status check.
    const StageHandler& m_on_stage;
    std::stop_token m_stop;
    AttemptLimits m_limits;
    std::unique_ptr<Client> m_client; // The current link, if any.
};

} // namespace

AttemptOutcome run_attempt(const Connect& connect, const hop::wifi::WifiCredentials& credentials,
                           const StageHandler& on_stage, std::stop_token stop,
                           AttemptLimits limits) {
    const std::optional<Configure> request = Configure{random_attempt_id(), credentials};
    return AttemptRun(connect, request, on_stage, std::move(stop), limits).run();
}

AttemptOutcome check_status(const Connect& connect, const StageHandler& on_stage,
                            std::stop_token stop, AttemptLimits limits) {
    const std::optional<Configure> no_request;
    return AttemptRun(connect, no_request, on_stage, std::move(stop), limits).run();
}

} // namespace hop::configurator
