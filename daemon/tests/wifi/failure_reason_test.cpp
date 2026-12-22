#include "wifi/failure_reason.hpp"
#include <gtest/gtest.h>
#include <nm-dbus-interface.h>

namespace {

using hop::daemon::wifi::result_for_device_failure;
using hop::provisioning::ResultCode;

/** NetworkManager reports a rejected passphrase as missing secrets when no agent can help. */
TEST(FailureReason, ReportsMissingSecretsAsAuthenticationFailure) {
    EXPECT_EQ(result_for_device_failure(NM_DEVICE_STATE_REASON_NO_SECRETS),
              ResultCode::AuthenticationFailed);
}

TEST(FailureReason, ReportsMissingNetwork) {
    EXPECT_EQ(result_for_device_failure(NM_DEVICE_STATE_REASON_SSID_NOT_FOUND),
              ResultCode::NetworkNotFound);
}

TEST(FailureReason, ReportsAddressFailures) {
    for (const NMDeviceStateReason reason :
         {NM_DEVICE_STATE_REASON_IP_CONFIG_UNAVAILABLE, NM_DEVICE_STATE_REASON_DHCP_START_FAILED,
          NM_DEVICE_STATE_REASON_DHCP_ERROR, NM_DEVICE_STATE_REASON_DHCP_FAILED,
          NM_DEVICE_STATE_REASON_IP_ADDRESS_DUPLICATE}) {
        EXPECT_EQ(result_for_device_failure(reason), ResultCode::NoAddress) << reason;
    }
}

/** Reasons that do not identify one cause fall back to the generic connection failure. */
TEST(FailureReason, ReportsAmbiguousReasonsAsConnectionFailure) {
    for (const NMDeviceStateReason reason :
         {NM_DEVICE_STATE_REASON_SUPPLICANT_DISCONNECT, NM_DEVICE_STATE_REASON_SUPPLICANT_TIMEOUT,
          NM_DEVICE_STATE_REASON_UNKNOWN}) {
        EXPECT_EQ(result_for_device_failure(reason), ResultCode::ConnectionFailed) << reason;
    }
}

/** A newer NetworkManager may report reasons that this header does not list yet. */
TEST(FailureReason, ReportsNewReasonsAsConnectionFailure) {
    EXPECT_EQ(result_for_device_failure(9999), ResultCode::ConnectionFailed);
}

} // namespace
