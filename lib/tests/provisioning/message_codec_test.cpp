#include "hop/provisioning/message_codec.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <gtest/gtest.h>
#include <initializer_list>
#include <limits>
#include <string>
#include <vector>

namespace {

using namespace hop::provisioning;
using hop::wifi::PersonalSecurity;

/** Message type codes, written out apart from the generated codec. */
enum class MessageType : std::uint8_t {
    Configure   = 1,
    Accepted    = 2,
    Progress    = 3,
    Result      = 4,
    GetStatus   = 5,
    Acknowledge = 6,
    Error       = 7,
    Idle        = 8,
};

/** Build a message without an attempt ID, whose header holds only the version and the type. */
std::vector<std::uint8_t> packet_without_attempt(MessageType type) {
    return {0xA1, 0, 0xA2, 0, 1, 1, static_cast<std::uint8_t>(type)};
}

/** Build a version 1 message for attempt 1, with the body under key 1 when one is given. */
std::vector<std::uint8_t> packet(MessageType type, std::initializer_list<std::uint8_t> body = {}) {
    std::vector<std::uint8_t> bytes{0xA1, 0, 0xA3, 0, 1, 1, static_cast<std::uint8_t>(type), 2, 1};
    if (body.size() != 0) {
        bytes[0] = 0xA2;
        bytes.push_back(1);
        bytes.insert(bytes.end(), body);
    }

    return bytes;
}

/** Build a Configure body for the SSID "HOP" with the given mode and passphrase length. */
std::vector<std::uint8_t> configure_packet(std::uint8_t mode, std::size_t length) {
    auto bytes =
        packet(MessageType::Configure, {0xA2, 0, 0x43, 'H', 'O', 'P', 1, 0xA2, 1, mode, 2});
    // CBOR puts a text length below 24 into the header byte, and a longer one after it.
    const auto size = static_cast<std::uint8_t>(length);
    if (length < 24) {
        bytes.push_back(0x60 + size);
    } else {
        bytes.insert(bytes.end(), {0x78, size});
    }

    bytes.insert(bytes.end(), length, 'p');
    return bytes;
}

/** Write each reply as the exact bytes the schema describes. */
TEST(MessageCodec, EncodesReplies) {
    std::array<std::uint8_t, MAX_REPLY_SIZE> output{};
    const auto check = [&](const Reply& reply, const std::vector<std::uint8_t>& expected) {
        const auto written = encode(reply, output);
        ASSERT_EQ(written, expected.size());
        EXPECT_TRUE(std::equal(expected.begin(), expected.end(), output.begin()));
    };

    check(Accepted{1}, packet(MessageType::Accepted));
    check(Progress{1, ProgressStage::Connecting}, packet(MessageType::Progress, {0xA1, 0, 1}));
    check(Result{1, std::nullopt}, packet(MessageType::Result, {0xA1, 0, 0xF5}));
    check(Result{1, ResultCode::Timeout}, packet(MessageType::Result, {0xA2, 0, 0xF4, 1, 5}));
    check(Error{1, ErrorCode::AttemptActive}, packet(MessageType::Error, {0xA1, 0, 2}));
    check(Idle{}, packet_without_attempt(MessageType::Idle));
}

/** Read each reply back, and never as a request. */
TEST(MessageCodec, DecodesRepliesOnlyAsReplies) {
    const auto check = [](const std::vector<std::uint8_t>& input, const Reply& expected) {
        EXPECT_EQ(decode_reply(input), expected);
        EXPECT_FALSE(decode_request(input).has_value());
    };

    check(packet(MessageType::Accepted), Accepted{1});
    check(packet(MessageType::Progress, {0xA1, 0, 1}), Progress{1, ProgressStage::Connecting});
    check(packet(MessageType::Result, {0xA1, 0, 0xF5}), Result{1, std::nullopt});
    check(packet(MessageType::Result, {0xA2, 0, 0xF4, 1, 5}), Result{1, ResultCode::Timeout});
    check(packet(MessageType::Error, {0xA1, 0, 2}), Error{1, ErrorCode::AttemptActive});
    check(packet_without_attempt(MessageType::Idle), Idle{});
}

/** GetStatus and Idle are about no particular attempt, so an attempt ID makes them malformed. */
TEST(MessageCodec, RejectsAnAttemptWhereNoneBelongs) {
    EXPECT_FALSE(decode_request(packet(MessageType::GetStatus)).has_value());
    EXPECT_FALSE(decode_reply(packet(MessageType::Idle)).has_value());
}

/** Keep codes this build does not know, so a newer device can still report them. */
TEST(MessageCodec, KeepsUnknownCodes) {
    const auto check = [](const std::vector<std::uint8_t>& input, const Reply& expected) {
        EXPECT_EQ(decode_reply(input), expected);
    };

    check(packet(MessageType::Progress, {0xA1, 0, 9}), Progress{1, ProgressStage{9}});
    check(packet(MessageType::Result, {0xA2, 0, 0xF4, 1, 9}), Result{1, ResultCode{9}});
    check(packet(MessageType::Error, {0xA1, 0, 9}), Error{1, ErrorCode{9}});
}

/** Read GetStatus and Acknowledge back, and never as replies. */
TEST(MessageCodec, DecodesQueriesOnlyAsRequests) {
    const auto query = packet_without_attempt(MessageType::GetStatus);
    const auto ack   = packet(MessageType::Acknowledge);
    EXPECT_EQ(decode_request(query), Request{GetStatus{}});
    EXPECT_EQ(decode_request(ack), Request{Acknowledge{1}});
    EXPECT_FALSE(decode_reply(query).has_value());
    EXPECT_FALSE(decode_reply(ack).has_value());

    std::array<std::uint8_t, MAX_REQUEST_SIZE> output{};
    EXPECT_EQ(encode(GetStatus{}, output), query.size());
    EXPECT_EQ(encode(Acknowledge{1}, output), ack.size());
}

/** Write the mode code and keep zero bytes inside the SSID. */
TEST(MessageCodec, RoundTripsConfigure) {
    const auto check = [](PersonalSecurity mode, std::uint8_t mode_code) {
        const Configure request{1, {std::string("A\0B", 3), "testpass", mode}};
        const auto expected = packet(MessageType::Configure,
                                     {0xA2, 0,    0x43, 'A', 0,   'B', 1,   0xA2, 1,   mode_code,
                                      2,    0x68, 't',  'e', 's', 't', 'p', 'a',  's', 's'});
        std::vector<std::uint8_t> output(expected.size());
        ASSERT_EQ(encode(request, output), expected.size());
        EXPECT_EQ(output, expected);
        EXPECT_EQ(decode_request(output), Request{request});
        EXPECT_FALSE(decode_reply(output).has_value());
    };

    check(PersonalSecurity::Wpa2Wpa3, 1);
    check(PersonalSecurity::Wpa3Only, 2);
}

/** Keep invalid credentials on the configurator. */
TEST(MessageCodec, RefusesToEncodeInvalidCredentials) {
    std::array<std::uint8_t, MAX_REQUEST_SIZE> output{};
    const Configure request{1, {"HOP", "bad\npass", PersonalSecurity::Wpa3Only}};
    EXPECT_FALSE(encode(request, output).has_value());
}

/** Decode text the C++ checks reject, so the device can answer InvalidCredentials. */
TEST(MessageCodec, LeavesTextChecksToTheCaller) {
    auto input         = configure_packet(1, 8);
    input.back()       = '\n';
    const auto decoded = decode_request(input);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_FALSE(hop::wifi::is_valid_credentials(std::get<Configure>(*decoded).credentials));
}

/** Keep the credentials after the transport wipes its buffer. */
TEST(MessageCodec, CopiesCredentials) {
    auto input         = configure_packet(1, 8);
    const auto decoded = decode_request(input);
    std::ranges::fill(input, 0);

    ASSERT_TRUE(decoded.has_value());
    const auto& credentials = std::get<Configure>(*decoded).credentials;
    EXPECT_EQ(credentials.ssid, "HOP");
    EXPECT_EQ(credentials.passphrase.view(), "pppppppp");
}

/** The decoder itself enforces the passphrase lengths of both modes. */
TEST(MessageCodec, ChecksPassphraseLength) {
    using namespace hop::wifi;
    EXPECT_FALSE(decode_request(configure_packet(1, WPA2_PASSPHRASE_MIN_LENGTH - 1)).has_value());
    EXPECT_TRUE(decode_request(configure_packet(1, WPA2_PASSPHRASE_MIN_LENGTH)).has_value());
    EXPECT_TRUE(decode_request(configure_packet(1, WPA2_PASSPHRASE_MAX_LENGTH)).has_value());
    EXPECT_FALSE(decode_request(configure_packet(1, WPA2_PASSPHRASE_MAX_LENGTH + 1)).has_value());
    EXPECT_FALSE(decode_request(configure_packet(2, 0)).has_value());
    EXPECT_TRUE(decode_request(configure_packet(2, WPA3_PASSPHRASE_MAX_LENGTH)).has_value());
    EXPECT_FALSE(decode_request(configure_packet(2, WPA3_PASSPHRASE_MAX_LENGTH + 1)).has_value());
}

/** Accept exactly one complete message per buffer. */
TEST(MessageCodec, RejectsTruncatedAndTrailingInput) {
    auto input = packet(MessageType::Accepted);
    for (std::size_t size = 0; size < input.size(); ++size) {
        EXPECT_FALSE(decode_reply(std::span(input).first(size)).has_value());
    }

    input.push_back(0);
    EXPECT_FALSE(decode_reply(input).has_value());
}

/** Reject other protocol versions and message types this version does not define. */
TEST(MessageCodec, RejectsUnknownVersionAndType) {
    auto version_2 = packet(MessageType::Accepted);
    version_2[4]   = 2;
    EXPECT_FALSE(decode_reply(version_2).has_value());

    auto type_9 = packet(MessageType::Accepted);
    type_9[6]   = 9;
    EXPECT_FALSE(decode_reply(type_9).has_value());
    EXPECT_FALSE(decode_request(type_9).has_value());
}

/** Fail cleanly when the output buffer is too small. */
TEST(MessageCodec, RejectsShortBuffer) {
    std::vector<std::uint8_t> output(packet(MessageType::Accepted).size() - 1);
    EXPECT_FALSE(encode(Accepted{1}, output).has_value());
    EXPECT_FALSE(encode(Accepted{1}, {}).has_value());
}

/** Every valid request fits MAX_REQUEST_SIZE, however long its fields are. */
TEST(MessageCodec, FitsTheLargestRequest) {
    const Configure request{std::numeric_limits<AttemptId>::max(),
                            {std::string(hop::wifi::SSID_MAX_LENGTH, 'S'),
                             std::string(hop::wifi::WPA3_PASSPHRASE_MAX_LENGTH, 'p'),
                             PersonalSecurity::Wpa3Only}};
    std::array<std::uint8_t, MAX_REQUEST_SIZE> output{};
    EXPECT_TRUE(encode(request, output).has_value());
}

/** Every reply fits MAX_REPLY_SIZE, even with the largest attempt ID and code. */
TEST(MessageCodec, FitsTheLargestReply) {
    constexpr auto LARGEST_ID   = std::numeric_limits<AttemptId>::max();
    constexpr auto LARGEST_CODE = std::numeric_limits<std::uint64_t>::max();
    std::array<std::uint8_t, MAX_REPLY_SIZE> output{};
    EXPECT_TRUE(encode(Accepted{LARGEST_ID}, output).has_value());
    EXPECT_TRUE(encode(Progress{LARGEST_ID, ProgressStage{LARGEST_CODE}}, output).has_value());
    EXPECT_TRUE(encode(Result{LARGEST_ID, ResultCode{LARGEST_CODE}}, output).has_value());
    EXPECT_TRUE(encode(Error{LARGEST_ID, ErrorCode{LARGEST_CODE}}, output).has_value());
}

} // namespace
