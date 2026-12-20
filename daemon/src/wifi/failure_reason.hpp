#ifndef HOP_DAEMON_SRC_WIFI_FAILURE_REASON_HPP
#define HOP_DAEMON_SRC_WIFI_FAILURE_REASON_HPP

#include "hop/provisioning/result_code.hpp"
#include <cstdint>

namespace hop::daemon::wifi {

/**
 * Map the reason NetworkManager gives for a failed Wi-Fi device to a result code.
 * Ambiguous and unknown reasons give AssociationFailed.
 */
[[nodiscard]]
hop::provisioning::ResultCode result_for_device_failure(std::uint32_t reason) noexcept;

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_FAILURE_REASON_HPP
