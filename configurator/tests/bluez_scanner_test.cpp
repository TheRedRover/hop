#include "bluez_scanner.hpp"
#include "fake_bluez.hpp"
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <gtest/gtest.h>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace {

using namespace std::chrono_literals;
using hop::configurator::BluezScanner;
using hop::configurator::ScanHandlers;
using hop::configurator::fake::FakeBluez;
using hop::transport::ble::parse_address;

using Ids = std::vector<std::string>;

// Long enough for a slow machine, and reached only when a test fails.
constexpr std::chrono::milliseconds TIMEOUT = 5s;

/** Runs the scanner against a fake BlueZ and records what it reports. */
class BluezScannerTest : public ::testing::Test {
  protected:
    void SetUp() override {
        ASSERT_TRUE(bluez.start());
    }

    void TearDown() override {
        scanner.reset();
        bluez.stop();
    }

    /** Start the scanner over the fake's bus and return its error. */
    int start_scanner() {
        int error = 0;
        ScanHandlers handlers{
            .on_nearby =
                [this](const Ids& device_ids) {
                    const std::lock_guard lock(m_mutex);
                    m_reports.push_back(device_ids);
                    m_reported.notify_all();
                },
            .on_failure =
                [this](int error) {
                    const std::lock_guard lock(m_mutex);
                    m_failure = error;
                    m_reported.notify_all();
                },
        };

        scanner = BluezScanner::start(bluez.bus(), std::move(handlers), error);
        return error;
    }

    /** Wait until the latest report names these devices. Return false on timeout. */
    bool wait_for_nearby(const Ids& expected) {
        std::unique_lock lock(m_mutex);
        return m_reported.wait_for(
            lock, TIMEOUT, [&] { return !m_reports.empty() && m_reports.back() == expected; });
    }

    /** Return every report so far. */
    std::vector<Ids> reports() {
        const std::lock_guard lock(m_mutex);
        return m_reports;
    }

    /** Wait for the scanner to report a failure, and return its error. */
    std::optional<int> wait_for_failure() {
        std::unique_lock lock(m_mutex);
        EXPECT_TRUE(m_reported.wait_for(lock, TIMEOUT, [&] { return m_failure.has_value(); }));
        return m_failure;
    }

    /** Let the scanner ask BlueZ a few more times, so that anything it would report has been. */
    void wait_for_more_lists() {
        ASSERT_TRUE(bluez.wait_for_lists(bluez.lists() + 2, TIMEOUT));
    }

    FakeBluez bluez;

  private:
    // Declared before the scanner, because its thread uses them until it stops.
    std::mutex m_mutex;
    std::condition_variable m_reported;
    std::vector<Ids> m_reports;
    std::optional<int> m_failure;

  protected:
    std::unique_ptr<BluezScanner> scanner;
};

TEST_F(BluezScannerTest, ReportsAHopDeviceInRange) {
    bluez.add_device({.name = "HOP-3F9A12C4"});
    ASSERT_EQ(start_scanner(), 0);

    EXPECT_TRUE(wait_for_nearby({"3F9A12C4"}));
    EXPECT_TRUE(bluez.discovering);
}

TEST_F(BluezScannerTest, ReportsOnlyChanges) {
    bluez.add_device({.name = "HOP-3F9A12C4"});
    ASSERT_EQ(start_scanner(), 0);
    ASSERT_TRUE(wait_for_nearby({"3F9A12C4"}));

    wait_for_more_lists();
    EXPECT_EQ(reports(), std::vector<Ids>{{"3F9A12C4"}});
}

TEST_F(BluezScannerTest, ReportsAllDevicesInRangeSorted) {
    bluez.add_device({.name = "HOP-3F9A12C4", .address = "B8:27:EB:00:00:02"});
    bluez.add_device({.name = "HOP-00000001", .address = "B8:27:EB:00:00:01"});
    ASSERT_EQ(start_scanner(), 0);

    EXPECT_TRUE(wait_for_nearby({"00000001", "3F9A12C4"}));
}

TEST_F(BluezScannerTest, IgnoresOtherDevices) {
    bluez.add_device({.name = "Phone"});
    bluez.add_device({.name = "HOP-3F9A12"});
    bluez.add_device({.name = "HOP-3f9a12c4"});
    bluez.add_device({.name = "HOP-00000001"});
    ASSERT_EQ(start_scanner(), 0);
    ASSERT_TRUE(wait_for_nearby({"00000001"}));

    wait_for_more_lists();
    EXPECT_EQ(reports(), std::vector<Ids>{{"00000001"}});
}

TEST_F(BluezScannerTest, IgnoresADeviceRememberedFromEarlier) {
    bluez.add_device({.name = "HOP-3F9A12C4", .in_range = false});
    bluez.add_device({.name = "HOP-00000001"});
    ASSERT_EQ(start_scanner(), 0);
    ASSERT_TRUE(wait_for_nearby({"00000001"}));

    wait_for_more_lists();
    EXPECT_EQ(reports(), std::vector<Ids>{{"00000001"}});
}

TEST_F(BluezScannerTest, IgnoresADeviceBehindARandomAddress) {
    bluez.add_device({.name = "HOP-3F9A12C4", .address_type = "random"});
    bluez.add_device({.name = "HOP-00000001"});
    ASSERT_EQ(start_scanner(), 0);
    ASSERT_TRUE(wait_for_nearby({"00000001"}));

    wait_for_more_lists();
    EXPECT_EQ(reports(), std::vector<Ids>{{"00000001"}});
}

TEST_F(BluezScannerTest, KnowsTheAddressOfAFoundDevice) {
    bluez.add_device({.name = "HOP-3F9A12C4", .address = "B8:27:EB:D6:41:8F"});
    ASSERT_EQ(start_scanner(), 0);
    ASSERT_TRUE(wait_for_nearby({"3F9A12C4"}));

    EXPECT_EQ(scanner->address_of("3F9A12C4"), parse_address("B8:27:EB:D6:41:8F"));
    EXPECT_FALSE(scanner->address_of("00000001").has_value());
}

TEST_F(BluezScannerTest, DisconnectsAFoundDevice) {
    bluez.add_device({.name = "HOP-00000001", .address = "B8:27:EB:00:00:01"});
    bluez.add_device({.name = "HOP-3F9A12C4", .address = "B8:27:EB:D6:41:8F"});
    ASSERT_EQ(start_scanner(), 0);
    ASSERT_TRUE(wait_for_nearby({"00000001", "3F9A12C4"}));

    EXPECT_EQ(scanner->disconnect("3F9A12C4"), 0);
    EXPECT_EQ(bluez.disconnected(), std::vector<std::string>{"/org/bluez/hci0/dev_1"});
}

TEST_F(BluezScannerTest, DisconnectsAGoneDevice) {
    bluez.add_device({.name = "HOP-3F9A12C4"});
    ASSERT_EQ(start_scanner(), 0);
    ASSERT_TRUE(wait_for_nearby({"3F9A12C4"}));
    bluez.remove_device("HOP-3F9A12C4");
    ASSERT_TRUE(wait_for_nearby({}));

    EXPECT_EQ(scanner->disconnect("3F9A12C4"), 0);
    EXPECT_EQ(bluez.disconnected(), std::vector<std::string>{"/org/bluez/hci0/dev_0"});
}

TEST_F(BluezScannerTest, RefusesToDisconnectAnUnknownDevice) {
    ASSERT_EQ(start_scanner(), 0);

    EXPECT_EQ(scanner->disconnect("3F9A12C4"), -EHOSTDOWN);
    EXPECT_TRUE(bluez.disconnected().empty());
}

TEST_F(BluezScannerTest, ReportsADeviceSwitchedOnLater) {
    ASSERT_EQ(start_scanner(), 0);
    wait_for_more_lists();

    bluez.add_device({.name = "HOP-3F9A12C4"});
    EXPECT_TRUE(wait_for_nearby({"3F9A12C4"}));
}

TEST_F(BluezScannerTest, ReportsADeviceThatGoesAndKeepsItsAddress) {
    bluez.add_device({.name = "HOP-3F9A12C4", .address = "B8:27:EB:D6:41:8F"});
    bluez.add_device({.name = "HOP-00000001", .address = "B8:27:EB:00:00:01"});
    ASSERT_EQ(start_scanner(), 0);
    ASSERT_TRUE(wait_for_nearby({"00000001", "3F9A12C4"}));

    bluez.remove_device("HOP-3F9A12C4");
    EXPECT_TRUE(wait_for_nearby({"00000001"}));
    EXPECT_EQ(scanner->address_of("3F9A12C4"), parse_address("B8:27:EB:D6:41:8F"));

    bluez.remove_device("HOP-00000001");
    EXPECT_TRUE(wait_for_nearby({}));
}

TEST_F(BluezScannerTest, DiscoversLeDevicesOnly) {
    ASSERT_EQ(start_scanner(), 0);
    scanner.reset();
    bluez.stop();

    EXPECT_EQ(bluez.transport_filter, "le");
}

TEST_F(BluezScannerTest, StopsDiscoveryWhenDestroyed) {
    ASSERT_EQ(start_scanner(), 0);
    ASSERT_TRUE(bluez.discovering);

    scanner.reset();
    EXPECT_FALSE(bluez.discovering);
}

TEST_F(BluezScannerTest, FailsWithoutAnAdapter) {
    bluez.has_adapter = false;

    EXPECT_EQ(start_scanner(), -ENODEV);
    EXPECT_EQ(scanner, nullptr);
    EXPECT_FALSE(bluez.discovering);
}

TEST_F(BluezScannerTest, ReportsARefusedDiscovery) {
    bluez.refuse_discovery = true;

    EXPECT_LT(start_scanner(), 0);
    EXPECT_EQ(scanner, nullptr);
}

TEST_F(BluezScannerTest, ReportsABlueZFailureAndStops) {
    // The first list finds the adapter and the second is the first scan.
    bluez.fail_lists_from = 2;
    ASSERT_EQ(start_scanner(), 0);

    const std::optional<int> failure = wait_for_failure();
    ASSERT_TRUE(failure.has_value());
    EXPECT_LT(*failure, 0);
    EXPECT_FALSE(bluez.discovering);
}

} // namespace
