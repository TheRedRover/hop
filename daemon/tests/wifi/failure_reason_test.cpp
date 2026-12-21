#include "wifi/failure_reason.hpp"
#include "wifi/nm_abi.hpp"
#include <gtest/gtest.h>

using hop::daemon::wifi::result_for_device_failure;
using hop::provisioning::ResultCode;
using namespace hop::daemon::wifi::nm;

/** Map missing secrets to an authentication failure when no agent can provide a replacement. */
TEST(FailureReason, ReportsMissingSecretsAsAuthenticationFailure) {
    EXPECT_EQ(result_for_device_failure(NM_DEVICE_STATE_REASON_NO_SECRETS),
              ResultCode::AuthenticationFailed);
}

TEST(FailureReason, ReportsMissingNetwork) {
    EXPECT_EQ(result_for_device_failure(NM_DEVICE_STATE_REASON_SSID_NOT_FOUND),
              ResultCode::NetworkNotFound);
}

TEST(FailureReason, ReportsAddressFailures) {
    EXPECT_EQ(result_for_device_failure(NM_DEVICE_STATE_REASON_IP_CONFIG_UNAVAILABLE),
              ResultCode::NoAddress);
    EXPECT_EQ(result_for_device_failure(NM_DEVICE_STATE_REASON_DHCP_FAILED), ResultCode::NoAddress);
    EXPECT_EQ(result_for_device_failure(NM_DEVICE_STATE_REASON_IP_ADDRESS_DUPLICATE),
              ResultCode::NoAddress);
}

/** Reasons that do not identify one cause fall back to the generic association failure. */
TEST(FailureReason, ReportsAmbiguousAndUnknownReasonsAsAssociationFailure) {
    EXPECT_EQ(result_for_device_failure(NM_DEVICE_STATE_REASON_SUPPLICANT_DISCONNECT),
              ResultCode::AssociationFailed);
    EXPECT_EQ(result_for_device_failure(NM_DEVICE_STATE_REASON_SUPPLICANT_TIMEOUT),
              ResultCode::AssociationFailed);
    EXPECT_EQ(result_for_device_failure(0), ResultCode::AssociationFailed);
    EXPECT_EQ(result_for_device_failure(9999), ResultCode::AssociationFailed);
}
