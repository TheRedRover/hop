#include "wifi/network_manager.hpp"
#include "fake_network_manager.hpp"
#include "wifi/profile_settings.hpp"
#include <cerrno>
#include <chrono>
#include <gtest/gtest.h>
#include <nm-dbus-interface.h>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace std::chrono_literals;
using hop::daemon::wifi::NetworkManager;
using hop::daemon::wifi::OWNER_VALUE;
using hop::daemon::wifi::Timeouts;
using hop::daemon::wifi::fake::FakeNetworkManager;
using hop::daemon::wifi::fake::StateChange;
using hop::provisioning::ResultCode;
using hop::systemd::EventLoop;
using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;

constexpr std::string_view WIFI_DEVICE   = "/org/freedesktop/NetworkManager/Devices/3";
constexpr std::string_view OTHER_ACTIVE  = "/org/freedesktop/NetworkManager/ActiveConnection/6";
constexpr std::string_view STALE_PROFILE = "/org/freedesktop/NetworkManager/Settings/11";

/** What a test sees of one attempt's end. */
struct Outcome {
    bool reported   = false;            ///< A callback ran.
    bool unresolved = false;            ///< It was the unresolved callback.
    std::optional<ResultCode> failure;  ///< What complete() received.
    bool profile_deleted_first = false; ///< The fake had deleted the profile by then.
};

class NetworkManagerTest : public ::testing::Test {
  protected:
    void SetUp() override {
        network_manager.devices = {{std::string(WIFI_DEVICE), NM_DEVICE_TYPE_WIFI}};
    }

    /** Start the fake and create the adapter with short time limits. */
    void create() {
        ASSERT_TRUE(network_manager.start());
        ASSERT_GE(sd_event_new(m_loop.reset_and_get_address()), 0);
        ASSERT_GE(sd_bus_attach_event(network_manager.bus(), m_loop.get(), 0), 0);

        int error = 0;
        adapter = NetworkManager::create(network_manager.bus(), m_loop.get(), {300ms, 50ms}, error);
        ASSERT_NE(adapter, nullptr) << error;
    }

    /** Run the loop for up to a second, until done() returns true. */
    template <typename Done>
    bool run_until(Done done) {
        const auto deadline = std::chrono::steady_clock::now() + 1s;
        while (!done() && std::chrono::steady_clock::now() < deadline) {
            sd_event_run(m_loop.get(), 10'000);
        }

        return done();
    }

    /** Start an attempt and run the loop until it ends. */
    Outcome connect(std::string ssid = "hop-dev") {
        Outcome outcome;
        NetworkManager::Callbacks callbacks{
            [&](std::optional<ResultCode> failure) {
                outcome.reported              = true;
                outcome.failure               = failure;
                outcome.profile_deleted_first = network_manager.profile_deleted;
            },
            [&] {
                outcome.reported   = true;
                outcome.unresolved = true;
            },
        };

        const WifiCredentials credentials{std::move(ssid), "passphrase",
                                          PersonalSecurity::Wpa3Only};
        EXPECT_TRUE(adapter->connect_async(credentials, std::move(callbacks)));

        // The contract forbids a callback during the call itself.
        EXPECT_FALSE(outcome.reported);
        EXPECT_TRUE(run_until([&] { return outcome.reported; }));
        return outcome;
    }

    // Declared in this order: the adapter goes first, then the loop, then the fake and its bus.
    FakeNetworkManager network_manager;
    EventLoop m_loop;
    std::unique_ptr<NetworkManager> adapter;
};

TEST_F(NetworkManagerTest, SavesTheProfileOnceTheDeviceIsActivated) {
    // A brief NEED_AUTH while NetworkManager loads the passphrase must not fail the attempt.
    network_manager.states_after_activation = {
        {NM_DEVICE_STATE_PREPARE},
        {NM_DEVICE_STATE_CONFIG},
        {NM_DEVICE_STATE_NEED_AUTH},
        {NM_DEVICE_STATE_PREPARE},
        {NM_DEVICE_STATE_CONFIG},
        {NM_DEVICE_STATE_IP_CONFIG, 0, 150ms},
        {NM_DEVICE_STATE_ACTIVATED, 0, 160ms},
    };
    ASSERT_NO_FATAL_FAILURE(create());

    const Outcome outcome = connect();
    network_manager.stop();

    EXPECT_FALSE(outcome.unresolved);
    EXPECT_EQ(outcome.failure, std::nullopt);
    EXPECT_TRUE(network_manager.profile_saved);
    EXPECT_FALSE(network_manager.profile_deleted);
    EXPECT_EQ(network_manager.activated_device, WIFI_DEVICE);
    EXPECT_EQ(network_manager.persist, "memory");
}

TEST_F(NetworkManagerTest, FailsWithoutAWifiDevice) {
    network_manager.devices = {};
    ASSERT_TRUE(network_manager.start());

    int error = 0;
    EXPECT_EQ(NetworkManager::create(network_manager.bus(), nullptr, {}, error), nullptr);
    EXPECT_EQ(error, -ENODEV);
}

TEST_F(NetworkManagerTest, DeletesStaleProfilesOnCreation) {
    network_manager.profiles = {
        {.path = std::string(STALE_PROFILE), .saved = false, .owner = std::string(OWNER_VALUE)},
    };
    ASSERT_NO_FATAL_FAILURE(create());
    network_manager.stop();

    EXPECT_EQ(network_manager.deleted_profiles, std::vector{std::string(STALE_PROFILE)});
}

/** Without the list the adapter cannot know whether a stale profile holds the device. */
TEST_F(NetworkManagerTest, FailsWhenProfilesCannotBeListed) {
    network_manager.refuse_list_profiles = true;
    ASSERT_TRUE(network_manager.start());

    int error = 0;
    EXPECT_EQ(NetworkManager::create(network_manager.bus(), nullptr, {}, error), nullptr);
    EXPECT_EQ(error, -EACCES);
}

TEST_F(NetworkManagerTest, RunsOneAttemptAtATime) {
    network_manager.states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    ASSERT_NO_FATAL_FAILURE(create());

    const WifiCredentials credentials{"hop-dev", "passphrase", PersonalSecurity::Wpa3Only};
    bool succeeded = false;
    ASSERT_TRUE(adapter->connect_async(
        credentials, {[&](auto failure) { succeeded = !failure.has_value(); }, [] { FAIL(); }}));
    EXPECT_FALSE(adapter->connect_async(credentials, {[](auto) { FAIL(); }, [] { FAIL(); }}));
    EXPECT_TRUE(run_until([&] { return succeeded; }));
}

/** A lasting NEED_AUTH means the access point rejected the passphrase. */
TEST_F(NetworkManagerTest, ReportsARejectedPassphraseAfterDeletingTheProfile) {
    network_manager.states_after_activation = {{NM_DEVICE_STATE_PREPARE},
                                               {NM_DEVICE_STATE_NEED_AUTH}};
    ASSERT_NO_FATAL_FAILURE(create());

    const Outcome outcome = connect();

    EXPECT_EQ(outcome.failure, ResultCode::AuthenticationFailed);
    EXPECT_TRUE(outcome.profile_deleted_first);
    EXPECT_FALSE(network_manager.profile_saved);
}

TEST_F(NetworkManagerTest, ReportsTheReasonOfAFailedDevice) {
    network_manager.states_after_activation = {
        {NM_DEVICE_STATE_PREPARE}, {NM_DEVICE_STATE_FAILED, NM_DEVICE_STATE_REASON_SSID_NOT_FOUND}};
    ASSERT_NO_FATAL_FAILURE(create());

    const Outcome outcome = connect();

    EXPECT_EQ(outcome.failure, ResultCode::NetworkNotFound);
    EXPECT_TRUE(outcome.profile_deleted_first);
}

TEST_F(NetworkManagerTest, TimesOutWhenTheDeviceKeepsConnecting) {
    network_manager.states_after_activation = {{NM_DEVICE_STATE_PREPARE}, {NM_DEVICE_STATE_CONFIG}};
    ASSERT_NO_FATAL_FAILURE(create());

    const Outcome outcome = connect();

    EXPECT_EQ(outcome.failure, ResultCode::Timeout);
    EXPECT_TRUE(outcome.profile_deleted_first);
}

/** A refused request creates no profile, so there is nothing to delete. */
TEST_F(NetworkManagerTest, ReportsARefusedActivation) {
    network_manager.refuse_activation = true;
    ASSERT_NO_FATAL_FAILURE(create());

    const Outcome outcome = connect();
    network_manager.stop();

    EXPECT_EQ(outcome.failure, ResultCode::ConnectionFailed);
    EXPECT_FALSE(network_manager.profile_deleted);
    EXPECT_FALSE(network_manager.profile_exists);
}

/** A profile that may still exist leaves the outcome unknown. */
TEST_F(NetworkManagerTest, CannotKnowTheOutcomeIfTheProfileStays) {
    network_manager.refuse_delete           = true;
    network_manager.states_after_activation = {
        {NM_DEVICE_STATE_FAILED, NM_DEVICE_STATE_REASON_SSID_NOT_FOUND}};
    ASSERT_NO_FATAL_FAILURE(create());

    const Outcome outcome = connect();
    network_manager.stop();

    EXPECT_TRUE(outcome.unresolved);
    EXPECT_TRUE(network_manager.profile_exists);
    EXPECT_FALSE(network_manager.profile_saved);
}

TEST_F(NetworkManagerTest, AcceptsAnSsidWithEmbeddedZeros) {
    network_manager.states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    ASSERT_NO_FATAL_FAILURE(create());

    const Outcome outcome = connect(std::string("hop\0dev", 7));

    EXPECT_FALSE(outcome.unresolved);
    EXPECT_EQ(outcome.failure, std::nullopt);
    EXPECT_TRUE(network_manager.profile_saved);
}

TEST_F(NetworkManagerTest, ChecksTheActiveConnectionOnce) {
    network_manager.states_after_activation = {{NM_DEVICE_STATE_ACTIVATED},
                                               {NM_DEVICE_STATE_ACTIVATED}};
    ASSERT_NO_FATAL_FAILURE(create());

    const Outcome outcome = connect();
    network_manager.stop();

    EXPECT_EQ(outcome.failure, std::nullopt);
    EXPECT_EQ(network_manager.active_connection_reads, 1);
    EXPECT_TRUE(network_manager.profile_saved);
}

/** The answer of the check is stale once the device leaves ACTIVATED. */
TEST_F(NetworkManagerTest, FailsWhenTheDeviceDisconnectsDuringTheCheck) {
    network_manager.disconnect_during_check = true;
    network_manager.states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    ASSERT_NO_FATAL_FAILURE(create());

    const Outcome outcome = connect();

    EXPECT_EQ(outcome.failure, ResultCode::Interrupted);
    EXPECT_TRUE(outcome.profile_deleted_first);
    EXPECT_FALSE(network_manager.profile_saved);
}

/** ACTIVATED can come from another profile that the device switched to. */
TEST_F(NetworkManagerTest, RejectsAnotherActiveConnection) {
    network_manager.active_connection       = OTHER_ACTIVE;
    network_manager.states_after_activation = {
        {NM_DEVICE_STATE_PREPARE}, {NM_DEVICE_STATE_DISCONNECTED}, {NM_DEVICE_STATE_ACTIVATED}};
    ASSERT_NO_FATAL_FAILURE(create());

    const Outcome outcome = connect();

    EXPECT_EQ(outcome.failure, ResultCode::Interrupted);
    EXPECT_TRUE(outcome.profile_deleted_first);
    EXPECT_FALSE(network_manager.profile_saved);
}

TEST_F(NetworkManagerTest, DeletesTheProfileWhenTheActiveConnectionIsUnreadable) {
    network_manager.refuse_active_connection = true;
    network_manager.states_after_activation  = {{NM_DEVICE_STATE_ACTIVATED}};
    ASSERT_NO_FATAL_FAILURE(create());

    const Outcome outcome = connect();

    EXPECT_EQ(outcome.failure, ResultCode::Interrupted);
    EXPECT_TRUE(outcome.profile_deleted_first);
    EXPECT_FALSE(network_manager.profile_saved);
}

TEST_F(NetworkManagerTest, UsesAFreshProfileUuidForEachAttempt) {
    network_manager.states_after_activation = {
        {NM_DEVICE_STATE_FAILED, NM_DEVICE_STATE_REASON_SSID_NOT_FOUND}};
    ASSERT_NO_FATAL_FAILURE(create());

    EXPECT_EQ(connect().failure, ResultCode::NetworkNotFound);
    EXPECT_EQ(connect().failure, ResultCode::NetworkNotFound);
    network_manager.stop();

    ASSERT_EQ(network_manager.profile_uuids.size(), 2U);
    EXPECT_NE(network_manager.profile_uuids[0], network_manager.profile_uuids[1]);
}

/** Destroying the adapter cancels the attempt, and neither callback runs. */
TEST_F(NetworkManagerTest, DestroyingTheAdapterRunsNoCallback) {
    network_manager.states_after_activation = {{NM_DEVICE_STATE_ACTIVATED, 0, 50ms}};
    ASSERT_NO_FATAL_FAILURE(create());

    const WifiCredentials credentials{"hop-dev", "passphrase", PersonalSecurity::Wpa3Only};
    ASSERT_TRUE(adapter->connect_async(credentials, {[](auto) { FAIL(); }, [] { FAIL(); }}));
    adapter.reset();

    // Let the reply and the signal arrive. A callback would fail the test.
    const auto deadline = std::chrono::steady_clock::now() + 100ms;
    run_until([&] { return std::chrono::steady_clock::now() >= deadline; });
}

/** A working association alone cannot survive a reboot. */
TEST_F(NetworkManagerTest, DeletesTheCandidateBeforeReportingASaveFailure) {
    network_manager.refuse_save             = true;
    network_manager.states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    ASSERT_NO_FATAL_FAILURE(create());

    const Outcome outcome = connect();
    network_manager.stop();

    EXPECT_FALSE(outcome.unresolved);
    EXPECT_EQ(outcome.failure, ResultCode::ConnectionFailed);
    EXPECT_TRUE(outcome.profile_deleted_first);
    EXPECT_FALSE(network_manager.profile_exists);
    EXPECT_FALSE(network_manager.profile_saved);
}

/** A failed rollback leaves a candidate that startup cleanup must deal with. */
TEST_F(NetworkManagerTest, CannotConfirmRollbackAfterASaveFailure) {
    network_manager.refuse_save             = true;
    network_manager.refuse_delete           = true;
    network_manager.states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    ASSERT_NO_FATAL_FAILURE(create());

    const Outcome outcome = connect();
    network_manager.stop();

    EXPECT_TRUE(outcome.unresolved);
    EXPECT_TRUE(network_manager.profile_exists);
    EXPECT_FALSE(network_manager.profile_saved);
}

/** A lost reply does not imply that NetworkManager refused the request. */
TEST_F(NetworkManagerTest, LeavesALostActivationReplyUnresolved) {
    network_manager.lose_activation_reply = true;
    ASSERT_NO_FATAL_FAILURE(create());

    const Outcome outcome = connect();
    network_manager.stop();

    EXPECT_TRUE(outcome.unresolved);
    EXPECT_TRUE(network_manager.profile_exists);
    EXPECT_FALSE(network_manager.profile_saved);
}

/** Without a usable activation path, the adapter cannot verify the connection. */
TEST_F(NetworkManagerTest, RejectsAMissingActivationPath) {
    network_manager.missing_activation_path = true;
    ASSERT_NO_FATAL_FAILURE(create());

    const Outcome outcome = connect();
    network_manager.stop();

    EXPECT_TRUE(outcome.unresolved);
    EXPECT_EQ(network_manager.active_connection_reads, 0);
    EXPECT_FALSE(network_manager.profile_saved);
}

} // namespace
