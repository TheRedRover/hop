#include "bluez_channel_opener.hpp"
#include "bluez_scanner.hpp"
#include "fake_bluez.hpp"
#include <cerrno>
#include <chrono>
#include <future>
#include <gtest/gtest.h>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

namespace {

using namespace std::chrono_literals;
using hop::configurator::BluezChannelOpener;
using hop::configurator::BluezScanner;
using hop::configurator::fake::FakeBluez;

/** Runs the opener with a scanner that has found one device in a fake BlueZ. */
class BluezChannelOpenerTest : public ::testing::Test {
  protected:
    void SetUp() override {
        bluez.add_device({.name = "HOP-3F9A12C4"});
        ASSERT_TRUE(bluez.start());

        std::future<void> found = m_found.get_future();
        int error               = 0;
        scanner                 = BluezScanner::start(
            bluez.bus(),
            {
                                .on_nearby  = [this](const std::vector<std::string>&) { m_found.set_value(); },
                                .on_failure = [](int) {},
            },
            error);
        ASSERT_EQ(error, 0);
        ASSERT_EQ(found.wait_for(5s), std::future_status::ready);
    }

    void TearDown() override {
        scanner.reset();
        bluez.stop();
    }

    FakeBluez bluez;

  private:
    // Set once, because the scanner reports its only device once.
    std::promise<void> m_found;

  protected:
    std::unique_ptr<BluezScanner> scanner;
};

TEST_F(BluezChannelOpenerTest, ReportsADeviceTheScannerHasNotFound) {
    BluezChannelOpener opener(*scanner);

    int error = 0;
    EXPECT_EQ(opener.open("00000001", {}, error), nullptr);
    EXPECT_EQ(error, -EHOSTDOWN);
}

TEST_F(BluezChannelOpenerTest, GivesUpWhenStoppedFirst) {
    BluezChannelOpener opener(*scanner);
    std::stop_source stop;
    stop.request_stop();

    int error = 0;
    EXPECT_EQ(opener.open("3F9A12C4", stop.get_token(), error), nullptr);
    EXPECT_EQ(error, -ECANCELED);

    // Without a socket there was no link to drop.
    EXPECT_TRUE(bluez.disconnected().empty());
}

TEST_F(BluezChannelOpenerTest, LeavesTheLinksAloneForAnUnknownDevice) {
    BluezChannelOpener opener(*scanner);

    int error = 0;
    EXPECT_EQ(opener.open("00000001", {}, error), nullptr);
    EXPECT_TRUE(bluez.disconnected().empty());
}

} // namespace
