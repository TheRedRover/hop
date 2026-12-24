#include "provisioning/completion_flag.hpp"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <string>
#include <unistd.h>

namespace {

using hop::daemon::provisioning::COMPLETION_FLAG_NAME;

constexpr const char* KEY_HEX = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";

/**
 * Starts hopd with its own configuration and state directory, as systemd would, and checks how
 * it exits. A system bus address that leads nowhere keeps every run away from the real
 * NetworkManager and BlueZ.
 */
class StartupTest : public ::testing::Test {
  protected:
    void SetUp() override {
        std::string pattern = std::filesystem::temp_directory_path() / "hopd-startup.XXXXXX";
        ASSERT_NE(mkdtemp(pattern.data()), nullptr);
        m_directory = pattern;
    }

    void TearDown() override {
        std::filesystem::remove_all(m_directory);
    }

    /** Write a file of the configuration or state directory. */
    void write(const std::string& name, const std::string& text) {
        std::ofstream(m_directory / name) << text << '\n';
    }

    /** Write a valid device ID and key. */
    void configure() {
        write("device-id", "A7F3B291");
        write("psk", KEY_HEX);
    }

    /** Replace the death test's child process with hopd. */
    [[noreturn]]
    void run_hopd(bool with_configuration = true, bool with_state = true) {
        // Without INVOCATION_ID hopd logs to stderr, where the test reads it.
        unsetenv("INVOCATION_ID");
        setenv("DBUS_SYSTEM_BUS_ADDRESS", "unix:path=/dev/null/hop-test", 1);

        if (with_configuration) {
            setenv("CONFIGURATION_DIRECTORY", m_directory.c_str(), 1);
        } else {
            unsetenv("CONFIGURATION_DIRECTORY");
        }

        if (with_state) {
            setenv("STATE_DIRECTORY", m_directory.c_str(), 1);
        } else {
            unsetenv("STATE_DIRECTORY");
        }

        execl(HOPD_PATH, "hopd", nullptr);
        _exit(127);
    }

    std::filesystem::path m_directory;
};

/** hopd runs only under systemd, which names the configuration directory. */
TEST_F(StartupTest, ReportsAMissingConfigurationDirectory) {
    EXPECT_EXIT(run_hopd(false), testing::ExitedWithCode(1),
                "Cannot find the configuration directory");
}

TEST_F(StartupTest, ReportsAMissingDeviceId) {
    EXPECT_EXIT(run_hopd(), testing::ExitedWithCode(1),
                "Cannot read the device ID from \\$CONFIGURATION_DIRECTORY/device-id");
}

TEST_F(StartupTest, ReportsAnInvalidDeviceId) {
    write("device-id", "not-an-id");
    EXPECT_EXIT(run_hopd(), testing::ExitedWithCode(1), "Cannot read the device ID");
}

TEST_F(StartupTest, ReportsAMissingKey) {
    write("device-id", "A7F3B291");
    EXPECT_EXIT(run_hopd(), testing::ExitedWithCode(1),
                "Cannot read the key from \\$CONFIGURATION_DIRECTORY/psk: No such file");
}

TEST_F(StartupTest, ReportsAnInvalidKey) {
    write("device-id", "A7F3B291");
    write("psk", "not-a-key");
    EXPECT_EXIT(run_hopd(), testing::ExitedWithCode(1),
                "Cannot read the key from \\$CONFIGURATION_DIRECTORY/psk: Invalid argument");
}

TEST_F(StartupTest, ReportsAMissingStateDirectory) {
    configure();
    EXPECT_EXIT(run_hopd(true, false), testing::ExitedWithCode(1),
                "Cannot find the state directory");
}

/** A configured device exits successfully before it opens the bus. */
TEST_F(StartupTest, SkipsAFinishedSetup) {
    configure();
    write(std::string(COMPLETION_FLAG_NAME), "");
    EXPECT_EXIT(run_hopd(), testing::ExitedWithCode(0), "Setup was completed earlier");
}

/** Something odd under the name of the flag is an error, not a finished or open setup. */
TEST_F(StartupTest, RefusesALinkAsTheCompletionFlag) {
    configure();
    std::filesystem::create_symlink("device-id", m_directory / COMPLETION_FLAG_NAME);
    EXPECT_EXIT(run_hopd(), testing::ExitedWithCode(1), "Cannot read the completion flag");
}

/** Without the bus hopd can do nothing, so it fails and lets systemd start it again. */
TEST_F(StartupTest, ReportsAnUnavailableSystemBus) {
    configure();
    EXPECT_EXIT(run_hopd(), testing::ExitedWithCode(1), "Cannot open the system bus");
}

} // namespace
