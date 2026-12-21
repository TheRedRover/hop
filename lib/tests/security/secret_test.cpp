#include "hop/security/secret.hpp"
#include <gtest/gtest.h>
#include <utility>

using hop::security::Secret;

/** A new secret contains the requested number of zero-initialized bytes. */
TEST(Secret, StartsZeroed) {
    const Secret secret(4);
    ASSERT_EQ(secret.bytes().size(), 4U);
    for (const auto byte : secret.bytes()) {
        EXPECT_EQ(byte, 0);
    }
}

/** Hand the same bytes to the new owner and leave the old one empty. */
TEST(Secret, MovesWithoutCopying) {
    Secret first(4);
    first.bytes()[0] = 0x42;
    const auto* data = first.bytes().data();

    Secret second(std::move(first));
    EXPECT_EQ(second.bytes().data(), data);
    EXPECT_EQ(second.bytes()[0], 0x42);
    EXPECT_TRUE(first.bytes().empty()); // NOLINT(*-use-after-move,*.Move)

    Secret third;
    third = std::move(second);
    EXPECT_EQ(third.bytes().data(), data);
    EXPECT_TRUE(second.bytes().empty()); // NOLINT(*-use-after-move,*.Move)
}
