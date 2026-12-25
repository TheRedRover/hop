#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGES_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGES_HPP

#include "hop/provisioning/codes.hpp"
#include "hop/wifi/credentials.hpp"
#include <cstdint>
#include <optional>
#include <variant>

namespace hop::provisioning {

/** Identify one provisioning attempt across reconnects. The configurator chooses it. */
using AttemptId = std::uint64_t;

/** Request a Wi-Fi connection with the supplied credentials. */
struct Configure {
    AttemptId attempt_id;
    wifi::WifiCredentials credentials;

    bool operator==(const Configure&) const = default;
};

/**
 * Ask about the device's current attempt, whichever it is. The reply carries its ID, so a
 * configurator that reconnects or restarts learns what the device is doing.
 */
struct GetStatus {
    bool operator==(const GetStatus&) const = default;
};

/** Acknowledge a successful result so the device can close setup. */
struct Acknowledge {
    AttemptId attempt_id;

    bool operator==(const Acknowledge&) const = default;
};

/** The device accepted the attempt. The Wi-Fi outcome is still pending. */
struct Accepted {
    AttemptId attempt_id;

    bool operator==(const Accepted&) const = default;
};

/** Report a nonterminal stage. */
struct Progress {
    AttemptId attempt_id;
    ProgressStage stage;

    bool operator==(const Progress&) const = default;
};

/** Report the outcome of an attempt. An absent error code means success. */
struct Result {
    AttemptId attempt_id;
    std::optional<ResultCode> error_code;

    bool operator==(const Result&) const = default;
};

/** Reject a request without changing the device state. */
struct Error {
    AttemptId attempt_id;
    ErrorCode code;

    bool operator==(const Error&) const = default;
};

/** Report that the device has no attempt, so it waits for Configure. */
struct Idle {
    bool operator==(const Idle&) const = default;
};

/** Messages the configurator sends to the device. */
using Request = std::variant<Configure, GetStatus, Acknowledge>;

/** Messages the device sends to the configurator. */
using Reply = std::variant<Accepted, Progress, Result, Error, Idle>;

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_MESSAGES_HPP
