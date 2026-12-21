#include "provisioning/completion_flag.hpp"
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <stdlib.h>
#include <string>
#include <unistd.h>

namespace {

/** Runs hopd with its own configuration and state directory, removed after the test. */
class StartupTest : public testing::Test {
  protected:
    void SetUp() override {
        std::string pattern = std::filesystem::temp_directory_path() / "hopd-test.XXXXXX";
        ASSERT_NE(mkdtemp(pattern.data()), nullptr);
        directory = pattern;
    }

    void TearDown() override {
        std::filesystem::remove_all(directory);
    }

    void write_device_id(const std::string& id) {
        std::ofstream(directory / "device-id") << id << '\n';
    }

    /** Write a made-up setup secret, or any other text. */
    void write_setup_secret(
        const std::string& text =
            "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f") {
        std::ofstream(directory / "setup-secret") << text << '\n';
    }

    /** Replace the death test's child process with hopd. */
    [[noreturn]]
    void run_hopd(bool with_state_directory = true) {
        unsetenv("INVOCATION_ID");
        setenv("CONFIGURATION_DIRECTORY", directory.c_str(), 1);
        if (with_state_directory) {
            setenv("STATE_DIRECTORY", directory.c_str(), 1);
        } else {
            unsetenv("STATE_DIRECTORY");
        }

        execl(HOPD_PATH, "hopd", nullptr);
        _exit(127);
    }

    std::filesystem::path directory;
};

TEST_F(StartupTest, ReportsMissingConfigurationDirectory) {
    EXPECT_EXIT(
        {
            unsetenv("INVOCATION_ID");
            unsetenv("CONFIGURATION_DIRECTORY");
            execl(HOPD_PATH, "hopd", nullptr);
            _exit(127);
        },
        testing::ExitedWithCode(1), "hopd: Cannot find the configuration directory");
}

TEST_F(StartupTest, ReportsMissingDeviceId) {
    EXPECT_EXIT(run_hopd(), testing::ExitedWithCode(1),
                "hopd: Cannot read the device ID from \\$CONFIGURATION_DIRECTORY/device-id");
}

TEST_F(StartupTest, ReportsInvalidDeviceId) {
    write_device_id("not-an-id");
    EXPECT_EXIT(run_hopd(), testing::ExitedWithCode(1), "hopd: Cannot read the device ID");
}

TEST_F(StartupTest, ReportsMissingSetupSecret) {
    write_device_id("1234ABCD");
    EXPECT_EXIT(run_hopd(), testing::ExitedWithCode(1),
                "hopd: Cannot read the setup secret from "
                "\\$CONFIGURATION_DIRECTORY/setup-secret: No such file");
}

TEST_F(StartupTest, ReportsInvalidSetupSecret) {
    write_device_id("1234ABCD");
    write_setup_secret("not-a-secret");
    EXPECT_EXIT(run_hopd(), testing::ExitedWithCode(1),
                "hopd: Cannot read the setup secret from "
                "\\$CONFIGURATION_DIRECTORY/setup-secret: Invalid argument");
}

TEST_F(StartupTest, ReportsMissingStateDirectory) {
    write_device_id("1234ABCD");
    write_setup_secret();
    EXPECT_EXIT(run_hopd(false), testing::ExitedWithCode(1),
                "hopd: Cannot find the state directory");
}

TEST_F(StartupTest, CompletionFlagSurvivesRestartAndSkipsTheSystemBus) {
    write_device_id("1234ABCD");
    write_setup_secret();
    const hop::daemon::provisioning::CompletionFlag flag(directory.c_str());
    EXPECT_EQ(flag.status(), 0);
    ASSERT_EQ(flag.create(), 0);
    EXPECT_EQ(std::filesystem::file_size(directory / "configured"), 0u);

    EXPECT_EXIT(
        {
            setenv("DBUS_SYSTEM_BUS_ADDRESS", "unix:path=/dev/null/hop-test", 1);
            run_hopd();
        },
        testing::ExitedWithCode(0), "Setup was completed earlier");
}

TEST_F(StartupTest, RefusesAnInvalidCompletionFlagWithoutOverwritingIt) {
    write_device_id("1234ABCD");
    write_setup_secret();
    std::filesystem::create_symlink("device-id", directory / "configured");
    const hop::daemon::provisioning::CompletionFlag flag(directory.c_str());
    EXPECT_EQ(flag.create(), -EEXIST);
    EXPECT_EXIT(run_hopd(), testing::ExitedWithCode(1), "Cannot check the setup completion flag");
}

TEST_F(StartupTest, MissingDirectoryIsNotAnUnconfiguredDevice) {
    const auto missing = directory / "missing";
    const hop::daemon::provisioning::CompletionFlag flag(missing.c_str());
    EXPECT_EQ(flag.status(), -ENOENT);
    EXPECT_EQ(flag.create(), -ENOENT);
}

TEST_F(StartupTest, ReportsUnavailableSystemBus) {
    write_device_id("1234ABCD");
    write_setup_secret();
    EXPECT_EXIT(
        {
            setenv("DBUS_SYSTEM_BUS_ADDRESS", "unix:path=/dev/null/hop-test", 1);
            run_hopd();
        },
        testing::ExitedWithCode(1), "hopd: Cannot open system D-Bus:");
}

} // namespace
