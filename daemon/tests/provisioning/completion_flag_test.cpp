#include "provisioning/completion_flag.hpp"
#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <gtest/gtest.h>
#include <string>

namespace {

using hop::daemon::provisioning::COMPLETION_FLAG_NAME;
using hop::daemon::provisioning::read_completion_flag;
using hop::daemon::provisioning::write_completion_flag;

/** Gives each test a fresh state directory and removes it afterwards. */
class CompletionFlagTest : public ::testing::Test {
  protected:
    void SetUp() override {
        std::string pattern = std::filesystem::temp_directory_path() / "hopd-state.XXXXXX";
        ASSERT_NE(mkdtemp(pattern.data()), nullptr);
        m_directory = pattern;
    }

    void TearDown() override {
        std::filesystem::remove_all(m_directory);
    }

    [[nodiscard]]
    std::filesystem::path flag() const {
        return m_directory / COMPLETION_FLAG_NAME;
    }

    std::filesystem::path m_directory;
};

/** A fresh device has never finished setup. */
TEST_F(CompletionFlagTest, ReportsNoFlagOnAFreshDevice) {
    EXPECT_EQ(read_completion_flag(m_directory.c_str()), 0);
}

/** The flag written after an acknowledgement is found on the next start. */
TEST_F(CompletionFlagTest, FindsTheFlagItWrote) {
    ASSERT_EQ(write_completion_flag(m_directory.c_str()), 0);

    EXPECT_EQ(read_completion_flag(m_directory.c_str()), 1);
    EXPECT_EQ(std::filesystem::file_size(flag()), 0U);
}

/** Something else under the name is neither trusted nor overwritten. */
TEST_F(CompletionFlagTest, RefusesALinkUnderItsName) {
    std::filesystem::create_symlink("elsewhere", flag());

    EXPECT_EQ(read_completion_flag(m_directory.c_str()), -EINVAL);
    EXPECT_EQ(write_completion_flag(m_directory.c_str()), -EEXIST);
    EXPECT_TRUE(std::filesystem::is_symlink(flag()));
}

/** A missing state directory is an error, not a device that still needs setup. */
TEST_F(CompletionFlagTest, ReportsAMissingDirectory) {
    const std::filesystem::path missing = m_directory / "missing";

    EXPECT_EQ(read_completion_flag(missing.c_str()), -ENOENT);
    EXPECT_EQ(write_completion_flag(missing.c_str()), -ENOENT);
}

} // namespace
