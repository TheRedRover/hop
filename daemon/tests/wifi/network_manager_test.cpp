#include "wifi/network_manager.hpp"
#include "wifi/nm_abi.hpp"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <gtest/gtest.h>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <thread>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using hop::daemon::wifi::ActivationId;
using hop::daemon::wifi::NetworkManager;
using hop::daemon::wifi::Timeouts;
using hop::provisioning::ResultCode;
using hop::wifi::PersonalAuth;
using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;
using namespace hop::daemon::wifi::nm;

namespace {

constexpr std::string_view WIRED_DEVICE = "/org/freedesktop/NetworkManager/Devices/1";
constexpr std::string_view WIFI_DEVICE = "/org/freedesktop/NetworkManager/Devices/3";
constexpr std::string_view PROFILE = "/org/freedesktop/NetworkManager/Settings/7";
constexpr std::string_view OTHER_PROFILE = "/org/freedesktop/NetworkManager/Settings/2";
constexpr std::string_view ACTIVE = "/org/freedesktop/NetworkManager/ActiveConnection/5";
inline constexpr std::string_view OTHER_ACTIVE =
    "/org/freedesktop/NetworkManager/ActiveConnection/6";
inline constexpr std::string_view ACCESS_POINT = "/org/freedesktop/NetworkManager/AccessPoint/4";
inline constexpr std::string_view IP4 = "/org/freedesktop/NetworkManager/IP4Config/1";
constexpr std::string_view PROFILE_UUID = "12345678-9abc-def0-1234-56789abcdef0";

// Device states the adapter passes through without acting on them.
constexpr std::uint32_t DISCONNECTED = 30;
constexpr std::uint32_t CONFIG = 50;
constexpr std::uint32_t IP_CONFIG = 70;

constexpr ActivationId ACTIVATION{42,
                                  {0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf0, 0x12, 0x34, 0x56,
                                   0x78, 0x9a, 0xbc, 0xde, 0xf0}};

/** One device state change: the new state and NetworkManager's reason for it. */
struct StateChange {
    std::uint32_t state;
    std::uint32_t reason = 0;
};

/**
 * The part of NetworkManager that the adapter uses, served over one end of a socket pair from
 * its own thread, because the adapter blocks on some calls.
 */
class FakeNetworkManager {
  public:
    /** Set before start(). */
    bool has_wifi = true;
    bool second_wifi = false;
    bool deny_device_type = false;
    bool reject_activation = false;
    bool deny_delete = false;
    /** States sent right after AddAndActivateConnection2 is answered. */
    std::vector<StateChange> states_after_activation;
    /** What find_outcome_async() sees: whether our profile exists and what the device is doing. */
    bool profile_exists = false;
    /** Fail the profile lookup as NetworkManager does when it cannot serve the request. */
    bool fail_lookup = false;
    std::uint32_t device_state = DISCONNECTED;
    std::string_view active_profile = "/";
    std::string_view active_path = ACTIVE;
    std::string_view active_uuid = PROFILE_UUID;
    std::uint32_t active_state = 2;
    bool binary_ssid = false;
    bool disconnect_during_verification = false;
    std::string_view ipv4_path = IP4;
    std::string_view address = "192.168.1.20";
    bool replace_after_lookup = false;
    bool replace_after_address = false;
    bool wrong_profile_ssid = false;
    bool wrong_ap_ssid = false;
    bool deny_settings = false;

    /** Read after stop(). */
    std::string activated_device;
    std::string persist;

    std::atomic<bool> deleted = false;
    std::atomic<bool> saved_to_disk = false;

    explicit FakeNetworkManager(int fd) : m_fd(fd) {}

    ~FakeNetworkManager() {
        stop();
    }

    void start() {
        sd_id128_t id{};
        ASSERT_GE(sd_id128_randomize(&id), 0);
        ASSERT_GE(sd_bus_new(&m_bus), 0);
        ASSERT_GE(sd_bus_set_fd(m_bus, m_fd, m_fd), 0);
        ASSERT_GE(sd_bus_set_server(m_bus, 1, id), 0);
        // Without a bus daemon there is no sender, so the fake names itself for the matches.
        ASSERT_GE(sd_bus_set_sender(m_bus, "org.freedesktop.NetworkManager"), 0);
        ASSERT_GE(sd_bus_add_fallback(m_bus, nullptr, "/", on_call, this), 0);
        ASSERT_GE(sd_bus_start(m_bus), 0);
        m_thread = std::thread([this] { run(); });
    }

    void stop() {
        if (m_thread.joinable()) {
            m_stop = true;
            m_thread.join();
        }

        m_bus = sd_bus_flush_close_unref(m_bus);
    }

    /** Send a state change from the fake's thread once the delay has passed. */
    void send_state(StateChange change, std::chrono::milliseconds delay = 0ms) {
        const std::lock_guard lock(m_mutex);
        m_queued.push_back({change, std::chrono::steady_clock::now() + delay});
    }

  private:
    void run() {
        while (!m_stop) {
            if (sd_bus_process(m_bus, nullptr) > 0) {
                continue;
            }

            std::vector<StateChange> due;
            {
                const std::lock_guard lock(m_mutex);
                const auto now = std::chrono::steady_clock::now();
                std::erase_if(m_queued, [&](const Queued& queued) {
                    if (queued.at > now) {
                        return false;
                    }

                    due.push_back(queued.change);
                    return true;
                });
            }

            for (const StateChange& change : due) {
                emit(change);
            }

            sd_bus_wait(m_bus, 10'000);
        }
    }

    void emit(StateChange change) {
        device_state = change.state;
        sd_bus_emit_signal(m_bus, WIFI_DEVICE.data(), "org.freedesktop.NetworkManager.Device",
                           "StateChanged", "uuu", change.state, 0U, change.reason);
    }

    static int on_call(sd_bus_message* call, void* userdata, sd_bus_error*) {
        auto* fake = static_cast<FakeNetworkManager*>(userdata);
        if (!sd_bus_message_is_method_call(call, nullptr, nullptr)) {
            return 0;
        }

        const std::string_view member = sd_bus_message_get_member(call);
        const std::string_view path = sd_bus_message_get_path(call);

        if (member == "GetDevices") {
            if (fake->has_wifi) {
                return sd_bus_reply_method_return(call, "ao", 2, WIRED_DEVICE.data(),
                                                  WIFI_DEVICE.data());
            }

            return sd_bus_reply_method_return(call, "ao", 1, WIRED_DEVICE.data());
        }

        if (member == "Get") {
            return fake->reply_property(call, path);
        }

        if (member == "AddAndActivateConnection2") {
            return fake->activate(call);
        }

        if (member == "GetAll" && path == ACTIVE) {
            return sd_bus_reply_method_return(
                call, "a{sv}", 5, "Connection", "o", fake->active_profile.data(), "Uuid", "s",
                fake->active_uuid.data(), "State", "u", fake->active_state, "Ip4Config", "o",
                fake->ipv4_path.data(), "Default", "b", 0);
        }

        if (member == "GetSettings" && path == PROFILE) {
            if (fake->deny_settings) {
                return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_ACCESS_DENIED, "Denied");
            }

            return sd_bus_reply_method_return(
                call, "a{sa{sv}}", 2, "connection", 1, "uuid", "s", PROFILE_UUID.data(),
                "802-11-wireless", 2, "mode", "s", "infrastructure", "ssid", "ay", 7, 'h', 'o', 'p',
                fake->binary_ssid ? 0 : '-', 'd', 'e', fake->wrong_profile_ssid ? 'x' : 'v');
        }

        if (member == "GetConnectionByUuid") {
            const char* uuid = nullptr;
            sd_bus_message_read(call, "s", &uuid);
            if (fake->fail_lookup) {
                return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_ACCESS_DENIED, "Denied");
            }

            if (fake->profile_exists && uuid == PROFILE_UUID) {
                return sd_bus_reply_method_return(call, "o", PROFILE.data());
            }

            return sd_bus_reply_method_errorf(
                call, "org.freedesktop.NetworkManager.Settings.InvalidConnection", "No profile");
        }

        if (member == "Update2" && path == PROFILE) {
            std::uint32_t flags = 0;
            sd_bus_message_skip(call, "a{sa{sv}}");
            sd_bus_message_read(call, "u", &flags);
            fake->saved_to_disk = (flags & NM_SETTINGS_UPDATE2_FLAG_TO_DISK) != 0;
            return sd_bus_reply_method_return(call, "a{sv}", 0);
        }

        if (member == "Delete" && path == PROFILE) {
            if (fake->deny_delete) {
                return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_ACCESS_DENIED, "Denied");
            }
            fake->deleted = true;
            fake->profile_exists = false;
            return sd_bus_reply_method_return(call, "");
        }

        return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_UNKNOWN_METHOD, "Not faked");
    }

    int reply_property(sd_bus_message* call, std::string_view path) {
        const char* interface = nullptr;
        const char* name = nullptr;
        sd_bus_message_read(call, "ss", &interface, &name);
        const std::string_view property = name;

        if (property == "DeviceType") {
            if (deny_device_type && path == WIRED_DEVICE) {
                return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_ACCESS_DENIED, "Denied");
            }

            const std::uint32_t type =
                (path == WIFI_DEVICE || second_wifi) ? NM_DEVICE_TYPE_WIFI : 1;
            return sd_bus_reply_method_return(call, "v", "u", type);
        }

        if (property == "State") {
            return sd_bus_reply_method_return(call, "v", "u", device_state);
        }

        if (property == "ActiveConnection") {
            const std::string_view active = active_profile == "/" ? "/" : active_path;
            return sd_bus_reply_method_return(call, "v", "o", active.data());
        }

        if (property == "Connection" && path == ACTIVE) {
            const int result = sd_bus_reply_method_return(call, "v", "o", active_profile.data());
            if (replace_after_lookup) {
                active_profile = OTHER_PROFILE;
                emit({NM_DEVICE_STATE_ACTIVATED});
            }

            return result;
        }

        if (property == "ActiveAccessPoint" && path == WIFI_DEVICE) {
            return sd_bus_reply_method_return(call, "v", "o", ACCESS_POINT.data());
        }

        if (property == "Ssid" && path == ACCESS_POINT) {
            return sd_bus_reply_method_return(call, "v", "ay", 7, 'h', 'o', 'p',
                                              binary_ssid ? 0 : '-', 'd', 'e',
                                              wrong_ap_ssid ? 'x' : 'v');
        }

        if (property == "AddressData" && path == IP4) {
            if (disconnect_during_verification) {
                emit({DISCONNECTED});
            }

            if (replace_after_address) {
                active_path = OTHER_ACTIVE;
            }

            if (address.empty()) {
                return sd_bus_reply_method_return(call, "v", "aa{sv}", 0);
            }

            return sd_bus_reply_method_return(call, "v", "aa{sv}", 2, 1, "address", "s",
                                              "169.254.3.4", 2, "prefix", "u", 24U, "address", "s",
                                              address.data());
        }

        return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_UNKNOWN_PROPERTY, "Not faked");
    }

    int activate(sd_bus_message* call) {
        const char* device = nullptr;
        const char* access_point = nullptr;
        sd_bus_message_skip(call, "a{sa{sv}}");
        sd_bus_message_read(call, "oo", &device, &access_point);
        activated_device = device;

        sd_bus_message_enter_container(call, 'a', "{sv}");
        while (sd_bus_message_enter_container(call, 'e', "sv") > 0) {
            const char* key = nullptr;
            const char* value = nullptr;
            sd_bus_message_read(call, "s", &key);
            sd_bus_message_read(call, "v", "s", &value);
            if (std::string_view(key) == "persist") {
                persist = value;
            }

            sd_bus_message_exit_container(call);
        }

        if (reject_activation) {
            return sd_bus_reply_method_errorf(
                call, "org.freedesktop.NetworkManager.PermissionDenied", "Not allowed");
        }

        profile_exists = true;
        if (active_profile == "/") {
            active_profile = PROFILE;
        }

        const int result =
            sd_bus_reply_method_return(call, "ooa{sv}", PROFILE.data(), ACTIVE.data(), 0);

        // The reply goes out first, as NetworkManager does.
        for (const StateChange& change : states_after_activation) {
            emit(change);
        }

        return result;
    }

    int m_fd;
    sd_bus* m_bus = nullptr;
    std::thread m_thread;
    std::atomic<bool> m_stop = false;
    std::mutex m_mutex;
    struct Queued {
        StateChange change;
        std::chrono::steady_clock::time_point at;
    };

    std::vector<Queued> m_queued;
};

/** What a test sees of one completion. */
struct Outcome {
    bool reported = false;
    std::optional<ResultCode> failure;
    bool reported_from_inside_the_call = false;
    /** The lookup failure was invoked instead of the completion. */
    bool lookup_failed = false;
    std::optional<ResultCode> cleanup;
    bool profile_deleted_first = false;
};

class NetworkManagerTest : public ::testing::Test {
  protected:
    void SetUp() override {
        int fds[2];
        ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds), 0);
        fake = std::make_unique<FakeNetworkManager>(fds[0]);
        m_client_fd = fds[1];
    }

    void TearDown() override {
        adapter.reset();
        sd_bus_flush_close_unref(m_bus);
        fake->stop();
        sd_event_unref(m_event);
    }

    /** Start the fake with the settings the test chose, then create the adapter. */
    void create() {
        fake->start();
        ASSERT_GE(sd_event_new(&m_event), 0);
        ASSERT_GE(sd_bus_new(&m_bus), 0);
        ASSERT_GE(sd_bus_set_fd(m_bus, m_client_fd, m_client_fd), 0);
        ASSERT_GE(sd_bus_start(m_bus), 0);
        ASSERT_GE(sd_bus_attach_event(m_bus, m_event, 0), 0);

        int error = 0;
        adapter = NetworkManager::create(m_bus, m_event, error, Timeouts{300ms, 50ms});
        create_error = error;
    }

    Outcome start_and_wait(std::string ssid = "hop-dev") {
        return run([this, &ssid](auto callbacks) {
            return adapter->start_async(
                ACTIVATION,
                {std::move(ssid), PersonalAuth("passphrase", PersonalSecurity::Wpa3Only)},
                std::move(callbacks));
        });
    }

    Outcome find_outcome_and_wait(std::optional<ResultCode> cleanup = {}) {
        return run([this, cleanup](auto callbacks) {
            return adapter->find_outcome_async(ACTIVATION, std::move(callbacks), cleanup);
        });
    }

    std::unique_ptr<FakeNetworkManager> fake;
    std::unique_ptr<NetworkManager> adapter;
    int create_error = 0;
    bool disconnect_before_delete = false;

    /** Dispatch bus events until the request finishes or the deadline passes. */
    template <typename Predicate> bool wait_until(Predicate done) {
        const auto deadline = std::chrono::steady_clock::now() + 1s;
        while (!done() && std::chrono::steady_clock::now() < deadline) {
            sd_event_run(m_event, 10'000);
        }
        return done();
    }

  private:
    /** Make the request and run the loop until the completion arrives or a second passes. */
    template <typename Request> Outcome run(Request request) {
        Outcome outcome;
        bool returned = false;

        NetworkManager::Callbacks callbacks{
            [&](std::optional<ResultCode> failure) {
                outcome.reported = true;
                outcome.failure = failure;
                outcome.reported_from_inside_the_call = !returned;
                outcome.profile_deleted_first = fake->deleted;
            },
            [&] {
                outcome.reported = true;
                outcome.lookup_failed = true;
                outcome.reported_from_inside_the_call = !returned;
            },
            [&](ResultCode code) {
                EXPECT_FALSE(fake->deleted);
                outcome.cleanup = code;
                if (disconnect_before_delete) {
                    sd_bus_close(m_bus);
                }
            },
        };
        const bool sent = request(std::move(callbacks));
        returned = true;
        EXPECT_TRUE(sent);

        EXPECT_TRUE(wait_until([&] { return outcome.reported; }));

        return outcome;
    }

    int m_client_fd = -1;
    sd_event* m_event = nullptr;
    sd_bus* m_bus = nullptr;
};

} // namespace

TEST_F(NetworkManagerTest, ASecondRequestCannotCancelAPendingLookup) {
    create();
    ASSERT_NE(adapter, nullptr);
    bool interrupted = false;
    ASSERT_TRUE(adapter->find_outcome_async(
        ACTIVATION, {[&](auto code) { interrupted = code == ResultCode::Interrupted; },
                     [] { ADD_FAILURE(); }}));
    EXPECT_FALSE(adapter->find_outcome_async(ACTIVATION,
                                             {[](auto) { ADD_FAILURE(); }, [] { ADD_FAILURE(); }}));
    EXPECT_TRUE(wait_until([&] { return interrupted; }));
}

TEST_F(NetworkManagerTest, RejectsAmbiguousDevicesWithoutTouchingTheActiveProfile) {
    fake->second_wifi = true;
    fake->active_profile = OTHER_PROFILE;
    create();
    fake->stop();

    EXPECT_EQ(adapter, nullptr);
    EXPECT_EQ(create_error, -ENOTUNIQ);
    EXPECT_TRUE(fake->activated_device.empty());
    EXPECT_FALSE(fake->deleted);
    EXPECT_FALSE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, RejectsAnUnknownDeviceTypeEvenWhenWifiIsAvailable) {
    fake->deny_device_type = true;
    create();
    fake->stop();

    EXPECT_EQ(adapter, nullptr);
    EXPECT_EQ(create_error, -EACCES);
    EXPECT_TRUE(fake->activated_device.empty());
    EXPECT_FALSE(fake->deleted);
    EXPECT_FALSE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, FailsWithoutWifiDevice) {
    fake->has_wifi = false;
    create();

    EXPECT_EQ(adapter, nullptr);
    EXPECT_EQ(create_error, -ENODEV);
}

/**
 * The first request for secrets only loads the stored passphrase. Association then takes longer
 * than the grace period for secrets, as it does on a real network, and must still succeed.
 */
TEST_F(NetworkManagerTest, SavesProfileAfterActivation) {
    fake->states_after_activation = {{NM_DEVICE_STATE_PREPARE},
                                     {CONFIG},
                                     {NM_DEVICE_STATE_NEED_AUTH},
                                     {NM_DEVICE_STATE_PREPARE},
                                     {CONFIG}};
    create();
    fake->send_state({IP_CONFIG}, 150ms);
    fake->send_state({NM_DEVICE_STATE_ACTIVATED}, 160ms);

    const Outcome outcome = start_and_wait();
    fake->stop();

    EXPECT_TRUE(outcome.reported);
    EXPECT_EQ(outcome.failure, std::nullopt);
    EXPECT_FALSE(outcome.reported_from_inside_the_call);
    EXPECT_TRUE(fake->saved_to_disk);
    EXPECT_FALSE(fake->deleted);
    EXPECT_EQ(fake->activated_device, WIFI_DEVICE);
    EXPECT_EQ(fake->persist, "memory");
}

/** A request for secrets that lasts means the access point rejected the passphrase. */
TEST_F(NetworkManagerTest, ReportsRejectedPassphraseAfterDeletingProfile) {
    fake->states_after_activation = {
        {NM_DEVICE_STATE_PREPARE}, {CONFIG}, {NM_DEVICE_STATE_NEED_AUTH},
        {NM_DEVICE_STATE_PREPARE}, {CONFIG}, {NM_DEVICE_STATE_NEED_AUTH}};
    create();

    const Outcome outcome = start_and_wait();

    EXPECT_EQ(outcome.failure, ResultCode::AuthenticationFailed);
    EXPECT_TRUE(outcome.profile_deleted_first);
    EXPECT_FALSE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, MapsDeviceFailureReason) {
    fake->states_after_activation = {
        {NM_DEVICE_STATE_PREPARE},
        {CONFIG},
        {NM_DEVICE_STATE_FAILED, NM_DEVICE_STATE_REASON_SSID_NOT_FOUND}};
    create();

    const Outcome outcome = start_and_wait();

    EXPECT_EQ(outcome.failure, ResultCode::NetworkNotFound);
    EXPECT_TRUE(outcome.profile_deleted_first);
}

TEST_F(NetworkManagerTest, TimesOutWhenDeviceStaysConnecting) {
    fake->states_after_activation = {{NM_DEVICE_STATE_PREPARE}, {CONFIG}};
    create();

    const Outcome outcome = start_and_wait();

    EXPECT_EQ(outcome.failure, ResultCode::Timeout);
    EXPECT_TRUE(outcome.profile_deleted_first);
}

/** A refused request creates no profile, so nothing is deleted. */
TEST_F(NetworkManagerTest, ReportsRefusedActivation) {
    fake->reject_activation = true;
    create();

    const Outcome outcome = start_and_wait();

    EXPECT_EQ(outcome.failure, ResultCode::AssociationFailed);
    EXPECT_FALSE(outcome.reported_from_inside_the_call);
    EXPECT_FALSE(fake->deleted);
}

/** An in-memory profile does not survive a reboot. */
TEST_F(NetworkManagerTest, ReportsMissingProfileAsInterrupted) {
    create();

    const Outcome outcome = find_outcome_and_wait();

    EXPECT_EQ(outcome.failure, ResultCode::Interrupted);
    EXPECT_FALSE(outcome.reported_from_inside_the_call);
}

TEST_F(NetworkManagerTest, DeniedDeletionRetainsTheFailureForRecovery) {
    fake->deny_delete = true;
    fake->states_after_activation = {
        {NM_DEVICE_STATE_FAILED, NM_DEVICE_STATE_REASON_SSID_NOT_FOUND}};
    create();
    const auto outcome = start_and_wait();
    fake->stop();
    EXPECT_TRUE(outcome.lookup_failed);
    EXPECT_EQ(outcome.cleanup, ResultCode::NetworkNotFound);
    EXPECT_TRUE(fake->profile_exists);
    EXPECT_FALSE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, UnsentDeletionLeavesTheCandidateForRecovery) {
    fake->states_after_activation = {
        {NM_DEVICE_STATE_FAILED, NM_DEVICE_STATE_REASON_SSID_NOT_FOUND}};
    create();
    disconnect_before_delete = true;

    const auto outcome = start_and_wait();
    fake->stop();

    EXPECT_TRUE(outcome.lookup_failed);
    EXPECT_EQ(outcome.cleanup, ResultCode::NetworkNotFound);
    EXPECT_TRUE(fake->profile_exists);
    EXPECT_FALSE(fake->deleted);
}

TEST_F(NetworkManagerTest, PendingDeletionNeverPromotesAnActiveCandidate) {
    fake->profile_exists = true;
    fake->active_profile = PROFILE;
    fake->device_state = NM_DEVICE_STATE_ACTIVATED;
    create();
    const auto outcome = find_outcome_and_wait(ResultCode::Timeout);
    EXPECT_EQ(outcome.failure, ResultCode::Timeout);
    EXPECT_FALSE(outcome.cleanup);
    EXPECT_TRUE(outcome.profile_deleted_first);
    EXPECT_FALSE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, MissingCandidateCompletesPendingDeletion) {
    create();
    const auto outcome = find_outcome_and_wait(ResultCode::Timeout);
    EXPECT_EQ(outcome.failure, ResultCode::Timeout);
    EXPECT_FALSE(fake->deleted);
}

TEST_F(NetworkManagerTest, ReportsFailedLookupInsteadOfOutcome) {
    fake->fail_lookup = true;
    create();

    const Outcome outcome = find_outcome_and_wait();

    EXPECT_TRUE(outcome.lookup_failed);
    EXPECT_FALSE(outcome.reported_from_inside_the_call);
    EXPECT_FALSE(fake->deleted);
}

/** The daemon may have stopped after the device connected but before the profile was saved. */
TEST_F(NetworkManagerTest, FindsActivatedConnectionAndSavesIt) {
    fake->profile_exists = true;
    fake->device_state = NM_DEVICE_STATE_ACTIVATED;
    fake->active_profile = PROFILE;
    create();

    const Outcome outcome = find_outcome_and_wait();

    EXPECT_EQ(outcome.failure, std::nullopt);
    EXPECT_FALSE(outcome.reported_from_inside_the_call);
    EXPECT_TRUE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, WaitsForConnectionStillInProgress) {
    fake->profile_exists = true;
    fake->device_state = CONFIG;
    fake->active_profile = PROFILE;
    create();

    fake->send_state({NM_DEVICE_STATE_ACTIVATED}, 20ms);

    const Outcome outcome = find_outcome_and_wait();

    EXPECT_EQ(outcome.failure, std::nullopt);
    EXPECT_TRUE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, ReportsRejectedPassphraseAfterRestart) {
    fake->profile_exists = true;
    fake->device_state = NM_DEVICE_STATE_NEED_AUTH;
    fake->active_profile = PROFILE;
    create();

    const Outcome outcome = find_outcome_and_wait();

    EXPECT_EQ(outcome.failure, ResultCode::AuthenticationFailed);
    EXPECT_TRUE(outcome.profile_deleted_first);
}

/** Another profile took the device, so the attempt can no longer succeed. */
TEST_F(NetworkManagerTest, ReportsReplacedConnectionAsInterrupted) {
    fake->profile_exists = true;
    fake->device_state = NM_DEVICE_STATE_ACTIVATED;
    fake->active_profile = OTHER_PROFILE;
    create();

    const Outcome outcome = find_outcome_and_wait();

    EXPECT_EQ(outcome.failure, ResultCode::Interrupted);
    EXPECT_TRUE(outcome.profile_deleted_first);
    EXPECT_FALSE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, PreservesEmbeddedZerosInTheSsid) {
    fake->binary_ssid = true;
    fake->states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    create();

    const auto outcome = start_and_wait(std::string("hop\0dev", 7));
    EXPECT_FALSE(outcome.lookup_failed);
    EXPECT_FALSE(outcome.failure);
    EXPECT_TRUE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, DoesNotWriteOrDeleteAReusedPathWithAnotherUuid) {
    fake->active_uuid = "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee";
    fake->states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    create();

    EXPECT_TRUE(start_and_wait().lookup_failed);
    EXPECT_FALSE(fake->saved_to_disk);
    EXPECT_FALSE(fake->deleted);
}

TEST_F(NetworkManagerTest, RejectsAnInactiveConnectionDespiteTheDeviceSignal) {
    fake->active_state = 3;
    fake->states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    create();

    EXPECT_EQ(start_and_wait().failure, ResultCode::Interrupted);
    EXPECT_FALSE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, CancelsPendingVerificationAfterDisconnect) {
    fake->disconnect_during_verification = true;
    fake->states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    create();

    const auto outcome = start_and_wait();
    EXPECT_EQ(outcome.failure, ResultCode::Interrupted);
    EXPECT_TRUE(outcome.profile_deleted_first);
    EXPECT_FALSE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, RejectsActivationOfAnotherProfile) {
    fake->active_profile = OTHER_PROFILE;
    fake->states_after_activation = {
        {NM_DEVICE_STATE_PREPARE}, {DISCONNECTED}, {NM_DEVICE_STATE_ACTIVATED}};
    create();

    const auto outcome = start_and_wait();
    EXPECT_EQ(outcome.failure, ResultCode::Interrupted);
    EXPECT_TRUE(outcome.profile_deleted_first);
    EXPECT_FALSE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, RechecksTheProfileAfterRecoveryStartsWaiting) {
    fake->profile_exists = true;
    fake->device_state = CONFIG;
    fake->active_profile = PROFILE;
    fake->replace_after_lookup = true;
    create();

    const auto outcome = find_outcome_and_wait();
    EXPECT_EQ(outcome.failure, ResultCode::Interrupted);
    EXPECT_TRUE(outcome.profile_deleted_first);
    EXPECT_FALSE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, RejectsAReplacedActivationOfTheSameProfile) {
    fake->states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    fake->replace_after_address = true;
    create();

    EXPECT_EQ(start_and_wait().failure, ResultCode::Interrupted);
    EXPECT_FALSE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, ChecksTheRequestedSsidEvenWhenProfileAndAccessPointAgree) {
    fake->states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    fake->wrong_profile_ssid = true;
    fake->wrong_ap_ssid = true;
    create();

    EXPECT_EQ(start_and_wait().failure, ResultCode::AssociationFailed);
    EXPECT_FALSE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, ComparesTheAccessPointWithTheRecoveredProfile) {
    fake->profile_exists = true;
    fake->device_state = NM_DEVICE_STATE_ACTIVATED;
    fake->active_profile = PROFILE;
    fake->wrong_ap_ssid = true;
    create();

    EXPECT_EQ(find_outcome_and_wait().failure, ResultCode::AssociationFailed);
    EXPECT_FALSE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, CannotVerifySettingsLeavesTheCandidateForRecovery) {
    fake->states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    fake->deny_settings = true;
    create();

    EXPECT_TRUE(start_and_wait().lookup_failed);
    EXPECT_FALSE(fake->deleted);
    EXPECT_FALSE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, RejectsMissingIpConfiguration) {
    fake->states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    fake->ipv4_path = "/";
    create();

    EXPECT_EQ(start_and_wait().failure, ResultCode::NoAddress);
    EXPECT_FALSE(fake->saved_to_disk);
}

class UnusableAddressTest : public NetworkManagerTest,
                            public testing::WithParamInterface<const char*> {};

TEST_P(UnusableAddressTest, RejectsActivationWithoutUsableIPv4) {
    fake->states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    fake->address = GetParam();
    create();

    const auto outcome = start_and_wait();
    EXPECT_EQ(outcome.failure, ResultCode::NoAddress);
    EXPECT_TRUE(outcome.profile_deleted_first);
    EXPECT_FALSE(fake->saved_to_disk);
}

INSTANTIATE_TEST_SUITE_P(Wifi, UnusableAddressTest,
                         testing::Values("", "0.0.0.0", "127.0.0.1", "169.254.1.2", "224.0.0.1",
                                         "255.255.255.255", "bad"));
