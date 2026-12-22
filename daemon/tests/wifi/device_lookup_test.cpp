#include "wifi/device_lookup.hpp"
#include "fake_network_manager.hpp"
#include <cerrno>
#include <gtest/gtest.h>
#include <nm-dbus-interface.h>

namespace {

using hop::daemon::wifi::find_wifi_device;
using hop::daemon::wifi::fake::FakeNetworkManager;

constexpr std::string_view WIRED      = "/org/freedesktop/NetworkManager/Devices/1";
constexpr std::string_view WIFI       = "/org/freedesktop/NetworkManager/Devices/3";
constexpr std::string_view OTHER_WIFI = "/org/freedesktop/NetworkManager/Devices/4";

class DeviceLookupTest : public ::testing::Test {
  protected:
    /** Start the fake and look the device up through it. */
    int find(std::string& device) {
        EXPECT_TRUE(network_manager.start());
        return find_wifi_device(network_manager.bus(), device);
    }

    FakeNetworkManager network_manager;
};

TEST_F(DeviceLookupTest, FindsTheWifiDevice) {
    network_manager.devices = {{std::string(WIRED), NM_DEVICE_TYPE_ETHERNET},
                               {std::string(WIFI), NM_DEVICE_TYPE_WIFI}};

    std::string device;
    EXPECT_EQ(find(device), 0);
    EXPECT_EQ(device, WIFI);
}

TEST_F(DeviceLookupTest, FailsWithoutAWifiDevice) {
    network_manager.devices = {{std::string(WIRED), NM_DEVICE_TYPE_ETHERNET}};

    std::string device;
    EXPECT_EQ(find(device), -ENODEV);
    EXPECT_TRUE(device.empty());
}

/** hopd cannot tell which adapter to use, so it refuses to guess. */
TEST_F(DeviceLookupTest, RejectsASecondWifiDevice) {
    network_manager.devices = {{std::string(WIFI), NM_DEVICE_TYPE_WIFI},
                               {std::string(OTHER_WIFI), NM_DEVICE_TYPE_WIFI}};

    std::string device;
    EXPECT_EQ(find(device), -ENOTUNIQ);
    EXPECT_TRUE(device.empty());
}

/** The unreadable device might be a second Wi-Fi adapter. */
TEST_F(DeviceLookupTest, FailsWhenADeviceTypeIsUnreadable) {
    network_manager.devices = {{std::string(WIRED), NM_DEVICE_TYPE_ETHERNET, false},
                               {std::string(WIFI), NM_DEVICE_TYPE_WIFI}};

    std::string device;
    EXPECT_EQ(find(device), -EACCES);
    EXPECT_TRUE(device.empty());
}

} // namespace
