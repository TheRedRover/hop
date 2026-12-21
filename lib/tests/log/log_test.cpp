#include "hop/log/log.hpp"
#include <gtest/gtest.h>

namespace {

using hop::log::parse_level;

/** Accept the syslog names that HOP_LOG_LEVEL documents. */
TEST(LogLevel, ParsesEverySupportedName) {
    EXPECT_EQ(parse_level("debug"), LOG_DEBUG);
    EXPECT_EQ(parse_level("info"), LOG_INFO);
    EXPECT_EQ(parse_level("notice"), LOG_NOTICE);
    EXPECT_EQ(parse_level("warning"), LOG_WARNING);
    EXPECT_EQ(parse_level("err"), LOG_ERR);
}

/** Reject other spellings so that a typo falls back to the default level. */
TEST(LogLevel, RejectsOtherNames) {
    for (const auto* name : {"", "DEBUG", "error", "verbose", "7", "info "}) {
        EXPECT_FALSE(parse_level(name).has_value()) << name;
    }
}

/** Run the message in a child process and check what reaches stderr. */
TEST(LogLevel, DropsMessagesBelowTheLevel) {
    EXPECT_EXIT(
        {
            unsetenv("INVOCATION_ID");
            setenv("HOP_LOG_LEVEL", "warning", 1);
            hop::log::message(LOG_INFO, "hidden");
            hop::log::message(LOG_WARNING, "shown");
            std::exit(0);
        },
        testing::ExitedWithCode(0), "^[^\n]*: shown\n$");
}

} // namespace
