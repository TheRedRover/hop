#ifndef HOP_DAEMON_SRC_WIFI_ACTIVATION_ID_HPP
#define HOP_DAEMON_SRC_WIFI_ACTIVATION_ID_HPP

#include "hop/provisioning/attempt_id.hpp"
#include "wifi/connection_uuid.hpp"

namespace hop::daemon::wifi {

/** Identifies one Wi-Fi connection: an attempt ID and the profile UUID created for it. */
struct ActivationId {
    hop::provisioning::AttemptId attempt_id;
    ConnectionUuid profile_uuid;

    /** Both fields must match. A reused attempt ID still gets a new profile UUID. */
    bool operator==(const ActivationId&) const = default;
};

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_ACTIVATION_ID_HPP
