#include "hop/security/wipe.hpp"
#include <array>
#include <cstdint>
#include <gtest/gtest.h>

namespace {

/** Overwrite every byte of the given range and nothing outside it. */
TEST(WipeMemory, ClearsOnlyTheGivenRange) {
    std::array<std::uint8_t, 6> bytes{1, 2, 3, 4, 5, 6};
    hop::security::wipe_memory(bytes.data() + 1, 4);
    EXPECT_EQ(bytes, (std::array<std::uint8_t, 6>{1, 0, 0, 0, 0, 6}));
}

} // namespace
