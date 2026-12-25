#include "hop/configurator/channel_opener.hpp"
#include "hop/configurator/queue.hpp"
#include "l2cap_transport.hpp"
#include "test_device.hpp"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <fcntl.h>
#include <gtest/gtest.h>
#include <mutex>
#include <nm-dbus-interface.h>
#include <optional>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <variant>

namespace {

using namespace std::chrono_literals;
using hop::configurator::AttemptOutcome;
using hop::configurator::AttemptQueue;
using hop::configurator::AttemptStage;
using hop::configurator::ChannelOpener;
using hop::configurator::Failed;
using hop::configurator::L2capTransport;
using hop::configurator::make_connect;
using hop::configurator::Succeeded;
using hop::configurator::Transport;
using hop::configurator::Unreachable;
using hop::end_to_end::TestDevice;
using hop::provisioning::ResultCode;
using hop::security::PreSharedKey;
using hop::security::TlsCredentials;
using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;

constexpr std::string_view DEVICE_ID   = "3F9A12C4";
constexpr std::string_view WIFI_DEVICE = "/org/freedesktop/NetworkManager/Devices/3";

// Synthetic keys, never staged on a real device.
constexpr std::string_view KEY = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
constexpr std::string_view OTHER_KEY =
    "f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff000102030405060708090a0b0c0d0e0f";

// Long enough for a slow machine, and reached only when a test fails.
constexpr std::chrono::milliseconds TIMEOUT = 10s;

/** Return the credentials of the test device with the given key. */
TlsCredentials credentials_with(std::string_view key) {
    return {std::string(DEVICE_ID), PreSharedKey::parse(key).value()};
}

/** Opens links to the test device over socket pairs, as BLE channels would carry them. */
class SocketPairOpener final : public ChannelOpener {
  public:
    /** Hand the links to the device. */
    explicit SocketPairOpener(TestDevice& device) : m_device(device) {}

    /** Make a new link and give the device its end. */
    std::unique_ptr<Transport> open(std::string_view /*device_id*/, std::stop_token /*stop*/,
                                    int& error) override {
        int fds[2];
        if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, fds) < 0) {
            error = -errno;
            return nullptr;
        }

        // hopd's event loop reads without blocking, as the listener accepts its sockets.
        fcntl(fds[0], F_SETFL, fcntl(fds[0], F_GETFL) | O_NONBLOCK);
        m_device.connect(fds[0]);

        ++links;
        m_latest = fds[1];
        return std::make_unique<L2capTransport>(fds[1], hop::transport::ble::Mtu{672, 672});
    }

    /** Cut the latest link, as when the device moves out of range. */
    void drop_latest_link() const {
        shutdown(m_latest, SHUT_RDWR);
    }

    std::atomic<int> links = 0; ///< How many links were opened.

  private:
    TestDevice& m_device;
    std::atomic<int> m_latest = -1;
};

/**
 * Configures a device through the configurator's queue, with hopd's parts on the other side of
 * each link.
 */
class ProvisioningTest : public ::testing::Test {
  protected:
    void SetUp() override {
        device.network_manager.devices = {{std::string(WIFI_DEVICE), NM_DEVICE_TYPE_WIFI}};
    }

    /** Start the device, configure it with the given key, and return the outcome. */
    std::optional<AttemptOutcome> configure(std::string_view key = KEY) {
        EXPECT_TRUE(device.start());

        AttemptQueue queue(
            1,
            {
                .on_stage = [this](std::size_t, AttemptStage stage) { on_stage(stage); },
                .on_outcome =
                    [this](std::size_t, const AttemptOutcome& outcome) {
                        const std::lock_guard lock(m_mutex);
                        m_outcome = outcome;
                        m_ended.notify_all();
                    },
            },
            {.reply = 5s, .reconnects = 3});
        queue.push(make_connect(opener, credentials_with(key), 2s), WIFI);

        std::unique_lock lock(m_mutex);
        EXPECT_TRUE(m_ended.wait_for(lock, TIMEOUT, [this] { return m_outcome.has_value(); }));
        return m_outcome;
    }

    const WifiCredentials WIFI{"hop-dev", "passphrase", PersonalSecurity::Wpa3Only};

    TestDevice device{credentials_with(KEY)};
    SocketPairOpener opener{device};
    bool drop_link_while_joining = false; ///< Cut the first link once the device accepts.

  private:
    /** Cut the first link when the device starts joining, if the test asks for it. */
    void on_stage(AttemptStage stage) {
        if (stage == AttemptStage::Configuring && drop_link_while_joining && opener.links == 1) {
            opener.drop_latest_link();
        }
    }

    std::mutex m_mutex;
    std::condition_variable m_ended;
    std::optional<AttemptOutcome> m_outcome;
};

TEST_F(ProvisioningTest, ConfiguresTheDeviceAndEndsSetup) {
    device.network_manager.states_after_activation = {{NM_DEVICE_STATE_PREPARE},
                                                      {NM_DEVICE_STATE_ACTIVATED, 0, 50ms}};

    const std::optional<AttemptOutcome> outcome = configure();
    ASSERT_TRUE(outcome.has_value());
    ASSERT_TRUE(std::holds_alternative<Succeeded>(*outcome));
    EXPECT_TRUE(std::get<Succeeded>(*outcome).acknowledged);
    EXPECT_TRUE(device.wait_for_setup_complete(TIMEOUT));
    EXPECT_TRUE(device.network_manager.profile_saved);
    EXPECT_EQ(opener.links, 1);
}

TEST_F(ProvisioningTest, ReportsARejectedPassphrase) {
    device.network_manager.states_after_activation = {{NM_DEVICE_STATE_PREPARE},
                                                      {NM_DEVICE_STATE_NEED_AUTH}};

    const std::optional<AttemptOutcome> outcome = configure();
    ASSERT_TRUE(outcome.has_value());
    ASSERT_TRUE(std::holds_alternative<Failed>(*outcome));
    EXPECT_EQ(std::get<Failed>(*outcome).code, ResultCode::AuthenticationFailed);
    EXPECT_FALSE(device.wait_for_setup_complete(0ms));
}

TEST_F(ProvisioningTest, FollowsTheJoinOverANewLink) {
    // The device joins after the first link is gone, so only the second one hears the result.
    device.network_manager.states_after_activation = {{NM_DEVICE_STATE_PREPARE},
                                                      {NM_DEVICE_STATE_ACTIVATED, 0, 500ms}};
    drop_link_while_joining                        = true;

    const std::optional<AttemptOutcome> outcome = configure();
    ASSERT_TRUE(outcome.has_value());
    ASSERT_TRUE(std::holds_alternative<Succeeded>(*outcome));
    EXPECT_TRUE(std::get<Succeeded>(*outcome).acknowledged);
    EXPECT_TRUE(device.wait_for_setup_complete(TIMEOUT));
    EXPECT_EQ(opener.links, 2);
}

TEST_F(ProvisioningTest, CannotReachADeviceWithAnotherKey) {
    const std::optional<AttemptOutcome> outcome = configure(OTHER_KEY);
    ASSERT_TRUE(outcome.has_value());
    ASSERT_TRUE(std::holds_alternative<Unreachable>(*outcome));
    EXPECT_EQ(std::get<Unreachable>(*outcome).error, -EPROTO);

    // The records of the fake are read once its thread has stopped.
    device.stop();
    EXPECT_TRUE(device.network_manager.profile_uuids.empty());
}

} // namespace
