#include <gtest/gtest.h>
#include <stdlib.h>
#include <unistd.h>

/** Check the startup diagnostic when the system bus is unavailable. */
TEST(Startup, ReportsUnavailableSystemBus) {
    EXPECT_EXIT(
        {
            unsetenv("INVOCATION_ID");
            setenv("DBUS_SYSTEM_BUS_ADDRESS", "unix:path=/dev/null/hop-test", 1);
            execl(HOPD_PATH, "hopd", nullptr);
            _exit(127);
        },
        testing::ExitedWithCode(1), "hopd: Cannot open system D-Bus:");
}
