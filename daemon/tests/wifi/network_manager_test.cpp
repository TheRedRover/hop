#include "wifi/network_manager.hpp"
#include "dbus/message.hpp"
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
inline constexpr std::string_view IP4 = "/org/freedesktop/NetworkManager/IP4Config/1";

// Device states the adapter passes through without acting on them.
constexpr std::uint32_t DISCONNECTED = 30;
constexpr std::uint32_t CONFIG = 50;
constexpr std::uint32_t IP_CONFIG = 70;

/** Mirror the profile UUID sent by the adapter, skipping all unrelated settings. */
int read_profile_uuid(sd_bus_message* call, std::string& uuid) {
    using hop::daemon::dbus::for_each_entry;
    return for_each_entry(call, "sa{sv}", [&] {
        const char* group = nullptr;
        if (sd_bus_message_read(call, "s", &group) <= 0) {
            return -EBADMSG;
        }

        if (std::string_view(group) != "connection") {
            return sd_bus_message_skip(call, "a{sv}");
        }

        return for_each_entry(call, "sv", [&] {
            const char* key = nullptr;
            if (sd_bus_message_read(call, "s", &key) <= 0) {
                return -EBADMSG;
            }

            if (std::string_view(key) != "uuid") {
                return sd_bus_message_skip(call, "v");
            }

            const char* value = nullptr;
            if (sd_bus_message_read(call, "v", "s", &value) <= 0) {
                return -EBADMSG;
            }

            uuid = value;
            return 0;
        });
    });
}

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
    /** Properties and signals to serve after AddAndActivateConnection2. */
    std::vector<StateChange> states_after_activation;
    std::string_view active_profile = PROFILE;
    std::string_view active_path = ACTIVE;
    std::string_view ipv4_path = IP4;
    std::uint32_t active_state = NM_ACTIVE_CONNECTION_STATE_ACTIVATED;
    bool has_wifi = true;
    bool second_wifi = false;
    bool deny_device_type = false;
    bool reject_activation = false;
    bool deny_delete = false;
    bool wrong_uuid = false;
    bool disconnect_during_verification = false;
    bool replace_during_verification = false;
    bool deny_active_properties = false;

    /** Read after stop(). */
    int connection_details_reads = 0;
    int active_path_reads = 0;
    bool profile_exists = false;
    std::vector<std::string> profile_uuids;
    std::string activated_device;
    std::string persist;

    std::atomic<bool> deleted = false;
    std::atomic<bool> saved_to_disk = false;

    /** Use the server end of the socket pair for the fake D-Bus service. */
    explicit FakeNetworkManager(int fd) : m_fd(fd) {}

    /** Join the worker before releasing its D-Bus state. */
    ~FakeNetworkManager() {
        stop();
    }

    /** Serve D-Bus calls asynchronously on a dedicated thread. */
    void start_async() {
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

    /** Join the worker so the test can inspect the recorded requests. */
    void stop() {
        if (m_thread.joinable()) {
            m_stop = true;
            m_thread.join();
        }

        m_bus = sd_bus_flush_close_unref(m_bus);
    }

    /** Queue a state change for asynchronous delivery after the requested delay. */
    void send_state_async(StateChange change, std::chrono::milliseconds delay = 0ms) {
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
            ++fake->connection_details_reads;
            if (fake->deny_active_properties) {
                return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_ACCESS_DENIED, "Denied");
            }

            if (fake->disconnect_during_verification) {
                fake->emit({DISCONNECTED});
            }

            if (fake->replace_during_verification) {
                fake->active_path = OTHER_ACTIVE;
            }

            const char* uuid = fake->wrong_uuid ? "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee"
                                                : fake->profile_uuids.back().c_str();
            return sd_bus_reply_method_return(call, "a{sv}", 5, "Connection", "o",
                                              fake->active_profile.data(), "Uuid", "s", uuid,
                                              "State", "u", fake->active_state, "Ip4Config", "o",
                                              fake->ipv4_path.data(), "Default", "b", 0);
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

        if (property == "ActiveConnection" && path == WIFI_DEVICE) {
            ++active_path_reads;
            return sd_bus_reply_method_return(call, "v", "o", active_path.data());
        }

        return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_UNKNOWN_PROPERTY, "Not faked");
    }

    int activate(sd_bus_message* call) {
        const char* device = nullptr;
        const char* access_point = nullptr;
        auto& uuid = profile_uuids.emplace_back();
        if (read_profile_uuid(call, uuid) < 0 || uuid.empty()) {
            return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_INVALID_ARGS, "Missing UUID");
        }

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
        const int result =
            sd_bus_reply_method_return(call, "ooa{sv}", PROFILE.data(), ACTIVE.data(), 0);

        // Deliver the activation paths before the simulated device state changes.
        for (const StateChange& change : states_after_activation) {
            emit(change);
        }

        return result;
    }

    int m_fd;
    std::atomic<bool> m_stop = false;
    sd_bus* m_bus = nullptr;
    std::thread m_thread;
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
    bool unresolved = false;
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

    /** Start the fake asynchronously before the adapter performs its blocking lookup. */
    void create() {
        fake->start_async();
        ASSERT_GE(sd_event_new(&m_event), 0);
        ASSERT_GE(sd_bus_new(&m_bus), 0);
        ASSERT_GE(sd_bus_set_fd(m_bus, m_client_fd, m_client_fd), 0);
        ASSERT_GE(sd_bus_start(m_bus), 0);
        ASSERT_GE(sd_bus_attach_event(m_bus, m_event, 0), 0);

        int error = 0;
        adapter = NetworkManager::create(m_bus, m_event, error, Timeouts{300ms, 50ms});
        create_error = error;
    }

    std::unique_ptr<FakeNetworkManager> fake;
    std::unique_ptr<NetworkManager> adapter;
    int create_error = 0;

    /** Run the event loop for up to one second and return whether the predicate is true. */
    template <typename Predicate> bool wait_until(Predicate done) {
        const auto deadline = std::chrono::steady_clock::now() + 1s;
        while (!done() && std::chrono::steady_clock::now() < deadline) {
            sd_event_run(m_event, 10'000);
        }
        return done();
    }

    /** Start Wi-Fi asynchronously and pump the loop for up to one second awaiting the result. */
    Outcome start_and_wait(std::string ssid = "hop-dev") {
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
                outcome.unresolved = true;
                outcome.reported_from_inside_the_call = !returned;
            },
        };
        const bool sent = adapter->start_async(
            {std::move(ssid), PersonalAuth("passphrase", PersonalSecurity::Wpa3Only)},
            std::move(callbacks));
        returned = true;
        EXPECT_TRUE(sent);

        EXPECT_TRUE(wait_until([&] { return outcome.reported; }));

        return outcome;
    }

  private:
    int m_client_fd = -1;
    sd_event* m_event = nullptr;
    sd_bus* m_bus = nullptr;
};

} // namespace

TEST_F(NetworkManagerTest, ASecondRequestCannotCancelAPendingActivation) {
    fake->states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    create();
    ASSERT_NE(adapter, nullptr);
    bool completed = false;
    const auto start_async = [&](auto on_complete) {
        return adapter->start_async(
            {"hop-dev", PersonalAuth("passphrase", PersonalSecurity::Wpa3Only)},
            {on_complete, [] { ADD_FAILURE(); }});
    };

    ASSERT_TRUE(start_async([&](auto failure) { completed = !failure; }));
    EXPECT_FALSE(start_async([](auto) { ADD_FAILURE(); }));
    EXPECT_TRUE(wait_until([&] { return completed; }));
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

/** A brief NEED_AUTH must not abort an association that outlasts the password grace period. */
TEST_F(NetworkManagerTest, SavesProfileAfterActivation) {
    fake->states_after_activation = {{NM_DEVICE_STATE_PREPARE},
                                     {CONFIG},
                                     {NM_DEVICE_STATE_NEED_AUTH},
                                     {NM_DEVICE_STATE_PREPARE},
                                     {CONFIG}};
    create();
    fake->send_state_async({IP_CONFIG}, 150ms);
    fake->send_state_async({NM_DEVICE_STATE_ACTIVATED}, 160ms);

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

/** A persistent NEED_AUTH must trigger deletion before reporting AuthenticationFailed. */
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

TEST_F(NetworkManagerTest, DeniedDeletionDoesNotReportACompletedAttempt) {
    fake->deny_delete = true;
    fake->states_after_activation = {
        {NM_DEVICE_STATE_FAILED, NM_DEVICE_STATE_REASON_SSID_NOT_FOUND}};
    create();
    const auto outcome = start_and_wait();
    fake->stop();
    EXPECT_TRUE(outcome.unresolved);
    EXPECT_TRUE(fake->profile_exists);
    EXPECT_FALSE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, AcceptsAnSsidWithEmbeddedZeros) {
    fake->states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    create();

    const auto outcome = start_and_wait(std::string("hop\0dev", 7));
    EXPECT_FALSE(outcome.unresolved);
    EXPECT_FALSE(outcome.failure);
    EXPECT_TRUE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, DoesNotWriteOrDeleteAReusedPathWithAnotherUuid) {
    fake->wrong_uuid = true;
    fake->states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    create();

    EXPECT_TRUE(start_and_wait().unresolved);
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

TEST_F(NetworkManagerTest, RepeatedActivationSignalDoesNotRestartVerification) {
    fake->states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}, {NM_DEVICE_STATE_ACTIVATED}};
    create();

    const auto outcome = start_and_wait();
    fake->stop();

    EXPECT_FALSE(outcome.unresolved);
    EXPECT_EQ(outcome.failure, std::nullopt);
    EXPECT_EQ(fake->connection_details_reads, 1);
    EXPECT_EQ(fake->active_path_reads, 1);
    EXPECT_TRUE(fake->saved_to_disk);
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

TEST_F(NetworkManagerTest, RejectsAReplacedActivationOfTheSameProfile) {
    fake->states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    fake->replace_during_verification = true;
    create();

    EXPECT_EQ(start_and_wait().failure, ResultCode::Interrupted);
    EXPECT_FALSE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, GeneratesANewProfileUuidForEachRetry) {
    fake->states_after_activation = {
        {NM_DEVICE_STATE_FAILED, NM_DEVICE_STATE_REASON_SSID_NOT_FOUND}};
    create();

    EXPECT_EQ(start_and_wait().failure, ResultCode::NetworkNotFound);
    EXPECT_EQ(start_and_wait().failure, ResultCode::NetworkNotFound);
    fake->stop();

    ASSERT_EQ(fake->profile_uuids.size(), 2u);
    EXPECT_NE(fake->profile_uuids[0], fake->profile_uuids[1]);
}

TEST_F(NetworkManagerTest, UsesTheProfileUuidSuppliedByThePiTool) {
    fake->states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    create();
    bool completed = false;
    ASSERT_TRUE(adapter->start_with_uuid_async(
        {0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0x4d, 0xef, 0x80, 0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc,
         0xde},
        {"hop-dev", PersonalAuth("passphrase", PersonalSecurity::Wpa3Only)},
        {[&](auto failure) { completed = !failure; }, [] { ADD_FAILURE(); }}));
    ASSERT_TRUE(wait_until([&] { return completed; }));
    fake->stop();

    ASSERT_EQ(fake->profile_uuids.size(), 1u);
    EXPECT_EQ(fake->profile_uuids.front(), "12345678-9abc-4def-8012-3456789abcde");
}

TEST_F(NetworkManagerTest, DoesNotDeleteAnUnverifiedProfile) {
    fake->states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    fake->deny_active_properties = true;
    create();

    EXPECT_TRUE(start_and_wait().unresolved);
    EXPECT_FALSE(fake->deleted);
    EXPECT_FALSE(fake->saved_to_disk);
}

TEST_F(NetworkManagerTest, RejectsMissingIpConfiguration) {
    fake->states_after_activation = {{NM_DEVICE_STATE_ACTIVATED}};
    fake->ipv4_path = "/";
    create();

    const auto outcome = start_and_wait();
    EXPECT_EQ(outcome.failure, ResultCode::NoAddress);
    EXPECT_TRUE(outcome.profile_deleted_first);
    EXPECT_FALSE(fake->saved_to_disk);
}
