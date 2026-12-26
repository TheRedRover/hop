#ifndef HOP_LIB_INCLUDE_HOP_CONFIGURATOR_ATTEMPT_HPP
#define HOP_LIB_INCLUDE_HOP_CONFIGURATOR_ATTEMPT_HPP

#include "hop/configurator/transport.hpp"
#include "hop/provisioning/messages.hpp"
#include <chrono>
#include <functional>
#include <memory>
#include <stop_token>
#include <variant>

namespace hop::configurator {

/**
 * Opens a new authenticated channel to the device, or returns nullptr and sets error. Finding the
 * device can take seconds, so it should give up soon after the stop token is triggered.
 */
using Connect = std::function<std::unique_ptr<Transport>(std::stop_token stop, int& error)>;

/** Where a running attempt stands, so that the table can show it. */
enum class AttemptStage {
    Connecting,   ///< Opening the channel and sending the request.
    Configuring,  ///< The device accepted and is joining the network.
    Reconnecting, ///< The link dropped, so asking for the outcome over a new one.
};

/** The device joined the network, possibly in an attempt from an earlier run. */
struct Succeeded {
    bool acknowledged; ///< The device was told to close setup.
};

/** The device could not join the network. Other settings may work. */
struct Failed {
    hop::provisioning::ResultCode code; ///< Why it could not.
};

/** The device refused the request without trying. */
struct Rejected {
    hop::provisioning::ErrorCode code; ///< Why it refused.
};

/**
 * The attempt could not reach its end over the links it had. Running it again is safe, because
 * it starts by asking the device what it is doing.
 */
struct Unreachable {
    int error; ///< Why: -EPROTO for a wrong key, -ECANCELED if stopped, or the last link error.
};

/** The device has nothing to report, so it is free to configure. Only a status check ends so. */
struct Free {};

/** The device is joining a network for an attempt it accepted earlier. Only a status check ends
 * so, because an attempt follows the join to its end. */
struct InProgress {};

/** How an attempt or a status check ended. */
using AttemptOutcome = std::variant<Succeeded, Failed, Rejected, Unreachable, Free, InProgress>;

/** How long an attempt keeps trying. */
struct AttemptLimits {
    /** The longest wait for the next reply. hopd gives the Wi-Fi join 60 seconds. */
    std::chrono::milliseconds reply = std::chrono::seconds(90);

    /** Lost links to recover from before the attempt gives up. */
    int reconnects = 3;

    /**
     * The longest wait for the device to hang up after an Acknowledge, which gets no reply.
     * Closing the link first could drop the Acknowledge on its way. hopd hangs up at once.
     */
    std::chrono::milliseconds hangup = std::chrono::seconds(2);
};

/** Receives the stage of the attempt each time it changes. */
using StageHandler = std::function<void(AttemptStage)>;

/**
 * Run one attempt to its end. Each link starts by asking the device for its status, so the
 * attempt picks up whatever the device is doing: it sends Configure only when the device is free,
 * follows an attempt that is already running, and acknowledges any success so that the device
 * closes setup. A success from an earlier run of the configurator counts too.
 *
 * The attempt picks a random ID, so that it never takes the replies about an attempt from an
 * earlier run for its own. Concurrent attempts need no coordination, because only one device
 * compares the ID.
 *
 * The call blocks, so the user interface runs it off its main thread.
 *
 * @param connect Opens each link to the device.
 * @param credentials The network to join. They are read only during the call.
 * @param on_stage Called as the attempt moves on.
 * @param stop Ends the attempt early, at the latest a fraction of a second after the request.
 * @param limits How long to keep trying.
 * @return How the attempt ended.
 */
[[nodiscard]]
AttemptOutcome run_attempt(const Connect& connect, const hop::wifi::WifiCredentials& credentials,
                           const StageHandler& on_stage, std::stop_token stop,
                           AttemptLimits limits = {});

/**
 * Ask the device what it is doing, without sending any network. A success it reports is
 * acknowledged, as an attempt would, because the configurator now knows it and the device can
 * close setup. A failure is reported whoever caused it, so the device can be started again.
 *
 * The call blocks, so the user interface runs it off its main thread.
 *
 * @param connect Opens each link to the device.
 * @param on_stage Called as the check moves on. It never reports Configuring.
 * @param stop Ends the check early, at the latest a fraction of a second after the request.
 * @param limits How long to keep trying.
 * @return Free, InProgress, Succeeded or Failed for what the device reported, or Rejected or
 *         Unreachable as for an attempt.
 */
[[nodiscard]]
AttemptOutcome check_status(const Connect& connect, const StageHandler& on_stage,
                            std::stop_token stop, AttemptLimits limits = {});

} // namespace hop::configurator

#endif // HOP_LIB_INCLUDE_HOP_CONFIGURATOR_ATTEMPT_HPP
