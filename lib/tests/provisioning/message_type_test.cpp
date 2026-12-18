#include "hop/provisioning/message_type.hpp"
#include <gtest/gtest.h>
#include <optional>

using hop::provisioning::MessageType;
using hop::provisioning::parse_message_type;

/** Decode the seven provisioning message codes defined by HOP v1. */
TEST(MessageType, DecodesKnownCodes) {
    EXPECT_EQ(parse_message_type(0x01), MessageType::Configure);
    EXPECT_EQ(parse_message_type(0x02), MessageType::Accepted);
    EXPECT_EQ(parse_message_type(0x03), MessageType::Progress);
    EXPECT_EQ(parse_message_type(0x04), MessageType::Result);
    EXPECT_EQ(parse_message_type(0x05), MessageType::GetResult);
    EXPECT_EQ(parse_message_type(0x06), MessageType::Acknowledge);
    EXPECT_EQ(parse_message_type(0x07), MessageType::Error);
}

/** Reject unassigned codes instead of treating them as valid messages. */
TEST(MessageType, RejectsUnknownCodes) {
    EXPECT_EQ(parse_message_type(0x00), std::nullopt);
    EXPECT_EQ(parse_message_type(0x08), std::nullopt);
    EXPECT_EQ(parse_message_type(0xFF), std::nullopt);
}

/** Use readable names in diagnostics, including for unknown codes. */
TEST(MessageType, FormatsMessageNames) {
    EXPECT_EQ(to_string(MessageType::GetResult), "GetResult");
    EXPECT_EQ(to_string(static_cast<MessageType>(0)), "Unknown");
}
