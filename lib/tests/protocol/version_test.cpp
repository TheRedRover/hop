#include <hop/protocol/version.hpp>
#include <gtest/gtest.h>

/** Accept the first HOP protocol version. */
TEST(ProtocolVersion, AcceptsVersionOne) {
    EXPECT_TRUE(hop::protocol::is_supported_version(1));
}

/** Reject unassigned and unknown versions. */
TEST(ProtocolVersion, RejectsUnsupportedVersions) {
    EXPECT_FALSE(hop::protocol::is_supported_version(0));
    EXPECT_FALSE(hop::protocol::is_supported_version(2));
    EXPECT_FALSE(hop::protocol::is_supported_version(255));
}
