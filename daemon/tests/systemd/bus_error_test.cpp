#include "systemd/bus_error.hpp"
#include <gtest/gtest.h>

namespace {

using hop::daemon::systemd::BusError;
using hop::daemon::systemd::error_text;

TEST(BusError, StartsUnset) {
    BusError error;
    EXPECT_FALSE(sd_bus_error_is_set(error.get()));
}

TEST(BusError, KeepsWhatTheCallStored) {
    BusError error;
    ASSERT_LT(sd_bus_error_set(error.get(), "org.example.Failed", "The device is busy"), 0);

    EXPECT_TRUE(sd_bus_error_has_name(error.get(), "org.example.Failed"));
    EXPECT_EQ(error_text(error.get()), "The device is busy");
}

TEST(BusErrorText, FallsBackToTheName) {
    const sd_bus_error error = SD_BUS_ERROR_MAKE_CONST("org.example.Failed", nullptr);
    EXPECT_EQ(error_text(&error), "org.example.Failed");
}

TEST(BusErrorText, DescribesAnUnsetError) {
    const sd_bus_error error = SD_BUS_ERROR_NULL;
    EXPECT_EQ(error_text(&error), "unknown D-Bus error");
}

} // namespace
