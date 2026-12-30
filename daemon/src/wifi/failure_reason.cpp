#include "wifi/failure_reason.hpp"
#include <nm-dbus-interface.h>

namespace hop::daemon::wifi {

using hop::provisioning::ResultCode;

ResultCode result_for_device_failure(std::uint32_t reason) noexcept {
    switch (reason) {
        // A rejected passphrase can lead to NO_SECRETS when no agent supplies a replacement.
        case NM_DEVICE_STATE_REASON_NO_SECRETS:
            return ResultCode::AuthenticationFailed;

        case NM_DEVICE_STATE_REASON_SSID_NOT_FOUND:
            return ResultCode::NetworkNotFound;

        case NM_DEVICE_STATE_REASON_IP_CONFIG_UNAVAILABLE:
        case NM_DEVICE_STATE_REASON_DHCP_START_FAILED:
        case NM_DEVICE_STATE_REASON_DHCP_ERROR:
        case NM_DEVICE_STATE_REASON_DHCP_FAILED:
        case NM_DEVICE_STATE_REASON_IP_ADDRESS_DUPLICATE:
            return ResultCode::NoAddress;

        // On a protected network NetworkManager reports a broken handshake or a slow join through
        // NEED_AUTH, not with these reasons. If they come anyway, they name no single cause.
        case NM_DEVICE_STATE_REASON_SUPPLICANT_DISCONNECT:
        case NM_DEVICE_STATE_REASON_SUPPLICANT_TIMEOUT:
        default:
            return ResultCode::ConnectionFailed;
    }
}

} // namespace hop::daemon::wifi
