#include "wifi/profile_cleanup.hpp"
#include "fake_network_manager.hpp"
#include "wifi/profile_settings.hpp"
#include <cerrno>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {

using hop::daemon::wifi::delete_stale_profiles;
using hop::daemon::wifi::OWNER_VALUE;
using hop::daemon::wifi::fake::FakeNetworkManager;
using hop::daemon::wifi::fake::FakeProfile;

const std::string STALE       = "/org/freedesktop/NetworkManager/Settings/11";
const std::string OTHER_STALE = "/org/freedesktop/NetworkManager/Settings/12";

/** An unsaved profile that hopd created. */
FakeProfile stale(const std::string& path) {
    return {.path = path, .saved = false, .owner = std::string(OWNER_VALUE)};
}

class ProfileCleanupTest : public ::testing::Test {
  protected:
    /** Start the fake, clean up through it, and stop it so its records can be read. */
    int clean_up() {
        EXPECT_TRUE(network_manager.start());
        const int result = delete_stale_profiles(network_manager.bus());
        network_manager.stop();
        return result;
    }

    FakeNetworkManager network_manager;
};

TEST_F(ProfileCleanupTest, DeletesOnlyUnsavedProfilesOfHopd) {
    network_manager.profiles = {
        stale(STALE),
        {.path  = "/org/freedesktop/NetworkManager/Settings/1",
         .saved = true,
         .owner = std::string(OWNER_VALUE)},
        {.path = "/org/freedesktop/NetworkManager/Settings/2", .saved = false},
        {.path = "/org/freedesktop/NetworkManager/Settings/3", .saved = false, .owner = "nmcli"},
    };

    EXPECT_EQ(clean_up(), 0);
    EXPECT_EQ(network_manager.deleted_profiles, std::vector<std::string>{STALE});
}

TEST_F(ProfileCleanupTest, SucceedsWithNothingToDelete) {
    EXPECT_EQ(clean_up(), 0);
    EXPECT_TRUE(network_manager.deleted_profiles.empty());
}

/** Without the list hopd cannot know whether a stale profile holds the device. */
TEST_F(ProfileCleanupTest, FailsWhenProfilesCannotBeListed) {
    network_manager.profiles             = {stale(STALE)};
    network_manager.refuse_list_profiles = true;

    EXPECT_EQ(clean_up(), -EACCES);
    EXPECT_TRUE(network_manager.deleted_profiles.empty());
}

/** One broken profile must not keep hopd from cleaning up the others or from starting. */
TEST_F(ProfileCleanupTest, SkipsAnUnreadableProfile) {
    FakeProfile unreadable   = stale(STALE);
    unreadable.readable      = false;
    network_manager.profiles = {unreadable, stale(OTHER_STALE)};

    EXPECT_EQ(clean_up(), 0);
    EXPECT_EQ(network_manager.deleted_profiles, std::vector<std::string>{OTHER_STALE});
}

TEST_F(ProfileCleanupTest, GoesOnAfterAFailedDelete) {
    FakeProfile undeletable  = stale(STALE);
    undeletable.deletable    = false;
    network_manager.profiles = {undeletable, stale(OTHER_STALE)};

    EXPECT_EQ(clean_up(), 0);
    EXPECT_EQ(network_manager.deleted_profiles, std::vector<std::string>{OTHER_STALE});
}

} // namespace
