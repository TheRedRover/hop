#include <hop/provisioning/accepted.hpp>
#include <gtest/gtest.h>
#include <array>
#include <cstdint>

/** Encode Accepted as a header-only CBOR map for attempt 42. */
TEST(Accepted, EncodesHeaderWithoutBody) {
    constexpr std::array<std::uint8_t, 10> expected{
        0xA1, 0x00, 0xA3, 0x00, 0x01, 0x01, 0x02, 0x02, 0x18, 0x2A,
    };
    std::array<std::uint8_t, expected.size()> output{};

    ASSERT_EQ(hop::provisioning::encode_accepted(42, output), expected.size());
    EXPECT_EQ(output, expected);
}

/** Fail when the buffer is one byte too small. */
TEST(Accepted, RejectsShortBuffer) {
    std::array<std::uint8_t, 9> output{};
    EXPECT_FALSE(hop::provisioning::encode_accepted(42, output).has_value());
}
