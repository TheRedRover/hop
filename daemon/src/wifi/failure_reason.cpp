#include "wifi/failure_reason.hpp"
#include "wifi/nm_abi.hpp"

namespace hop::daemon::wifi {

hop::provisioning::ResultCode result_for_device_failure(std::uint32_t reason) noexcept {
    using hop::provisioning::ResultCode;

    switch (reason) {
        // Without a secret agent, NetworkManager reports a rejected passphrase as missing
        // secrets: it asks for new ones after the handshake fails and nobody answers.
        case nm::NM_DEVICE_STATE_REASON_NO_SECRETS:
            return ResultCode::AuthenticationFailed;

        case nm::NM_DEVICE_STATE_REASON_SSID_NOT_FOUND:
            return ResultCode::NetworkNotFound;

        case nm::NM_DEVICE_STATE_REASON_IP_CONFIG_UNAVAILABLE:
        case nm::NM_DEVICE_STATE_REASON_DHCP_START_FAILED:
        case nm::NM_DEVICE_STATE_REASON_DHCP_ERROR:
        case nm::NM_DEVICE_STATE_REASON_DHCP_FAILED:
        case nm::NM_DEVICE_STATE_REASON_IP_ADDRESS_DUPLICATE:
            return ResultCode::NoAddress;

        // A disconnect or timeout during association can mean a wrong passphrase, a weak signal
        // or a busy access point.
        case nm::NM_DEVICE_STATE_REASON_SUPPLICANT_DISCONNECT:
        case nm::NM_DEVICE_STATE_REASON_SUPPLICANT_TIMEOUT:
        default:
            return ResultCode::AssociationFailed;
    }
}

} // namespace hop::daemon::wifi
