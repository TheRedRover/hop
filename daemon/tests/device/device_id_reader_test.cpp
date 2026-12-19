#include "device/device_id_reader.hpp"
#include <gtest/gtest.h>
#include <optional>
#include <sstream>

/** Read the device ID without the trailing newline. */
TEST(DeviceIdReader, AcceptsNewlineTerminatedId) {
    std::istringstream input("A7F3B291\n");

    EXPECT_EQ(hop::daemon::device::read_device_id(input), "A7F3B291");
}

/** Accept a single ID without a trailing newline. */
TEST(DeviceIdReader, AcceptsIdWithoutNewline) {
    std::istringstream input("A7F3B291");
    EXPECT_EQ(hop::daemon::device::read_device_id(input), "A7F3B291");
}

/** Reject an empty file. */
TEST(DeviceIdReader, RejectsEmptyFile) {
    std::istringstream input;
    EXPECT_EQ(hop::daemon::device::read_device_id(input), std::nullopt);
}

/** Reject a malformed ID. */
TEST(DeviceIdReader, RejectsInvalidId) {
    std::istringstream input("A7F3B29G\n");
    EXPECT_EQ(hop::daemon::device::read_device_id(input), std::nullopt);
}

/** Reject a stream with a read error. */
TEST(DeviceIdReader, RejectsReadError) {
    std::istringstream input("A7F3B291\n");
    input.setstate(std::ios::badbit);
    EXPECT_EQ(hop::daemon::device::read_device_id(input), std::nullopt);
}

/** Reject additional lines, including blank ones. */
TEST(DeviceIdReader, RejectsExtraLines) {
    std::istringstream second_id("A7F3B291\n01234567\n");
    std::istringstream blank_line("A7F3B291\n\n");
    EXPECT_EQ(hop::daemon::device::read_device_id(second_id), std::nullopt);
    EXPECT_EQ(hop::daemon::device::read_device_id(blank_line), std::nullopt);
}

/** Stop at the ID boundary even when the line is much longer. */
TEST(DeviceIdReader, RejectsOversizedInputWithoutReadingTheWholeLine) {
    std::istringstream input("A7F3B291EXTRA");
    EXPECT_FALSE(hop::daemon::device::read_device_id(input));
    EXPECT_EQ(input.peek(), 'E');
}
