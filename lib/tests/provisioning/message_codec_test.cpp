#include "hop/provisioning/message_codec.hpp"
#include "hop_decode.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <gtest/gtest.h>
#include <limits>
#include <string>
#include <type_traits>
#include <vector>

namespace {

constexpr std::array<std::uint8_t, 10> ACCEPTED_42{
    0xA1, 0x00, 0xA3, 0x00, 0x01, 0x01, 0x02, 0x02, 0x18, 0x2A,
};

} // namespace

/** Decode a reference message and verify its exact wire representation. */
TEST(MessageCodec, RoundTripsAccepted) {
    message_r message{};
    std::size_t used = 0;
    ASSERT_EQ(cbor_decode_message(ACCEPTED_42.data(), ACCEPTED_42.size(), &message, &used),
              ZCBOR_SUCCESS);
    ASSERT_EQ(used, ACCEPTED_42.size());
    ASSERT_EQ(message.message_choice, message_r::message_accepted_m_c);
    EXPECT_EQ(message.accepted_m.attempt_id_m, 42u);

    std::array<std::uint8_t, ACCEPTED_42.size()> output{};
    const auto written = hop::provisioning::encode(hop::provisioning::Accepted{42}, output);
    ASSERT_EQ(written, output.size());
    EXPECT_EQ(output, ACCEPTED_42);
}

/** Distinguish messages that share the same header layout. */
TEST(MessageCodec, RecognizesGetResult) {
    auto input = ACCEPTED_42;
    input[6] = 0x05;
    message_r message{};
    std::size_t used = 0;
    ASSERT_EQ(cbor_decode_message(input.data(), input.size(), &message, &used), ZCBOR_SUCCESS);
    EXPECT_EQ(message.message_choice, message_r::message_get_result_m_c);
}

/** Reject every incomplete prefix, including empty input. */
TEST(MessageCodec, RejectsTruncatedInput) {
    for (std::size_t size = 0; size < ACCEPTED_42.size(); ++size) {
        message_r message{};
        std::size_t used = 0;
        EXPECT_NE(cbor_decode_message(ACCEPTED_42.data(), size, &message, &used), ZCBOR_SUCCESS);
    }
}

/** HOP accepts exactly one complete CBOR message per buffer. */
TEST(MessageCodec, RequiresExactlyOneMessage) {
    constexpr std::array<std::uint8_t, 11> input{
        0xA1, 0x00, 0xA3, 0x00, 0x01, 0x01, 0x02, 0x02, 0x18, 0x2A, 0x00,
    };
    EXPECT_TRUE(hop::provisioning::decode_reply(ACCEPTED_42).has_value());
    EXPECT_FALSE(hop::provisioning::decode_reply(input).has_value());
}

/** Fail when the buffer is one byte too small. */
TEST(MessageCodec, RejectsShortBuffer) {
    const hop::provisioning::Accepted confirmation{42};
    std::array<std::uint8_t, ACCEPTED_42.size() - 1> output{};
    EXPECT_FALSE(hop::provisioning::encode(confirmation, output));
    EXPECT_FALSE(hop::provisioning::encode(confirmation, {}));
}

namespace {
using namespace hop::provisioning;

/** Protocol version and message type codes, written out apart from the generated codec. */
constexpr std::uint8_t VERSION = 1;

enum class MessageType : std::uint8_t {
    Configure = 1,
    Accepted = 2,
    Progress = 3,
    Result = 4,
    GetResult = 5,
    Acknowledge = 6,
    Error = 7,
};

/** Build a v1 test vector from the independent C++ codes. */
std::vector<std::uint8_t> packet(MessageType type, std::initializer_list<std::uint8_t> body = {}) {
    std::vector<std::uint8_t> bytes{0xA1, 0, 0xA3, 0, VERSION, 1, static_cast<std::uint8_t>(type),
                                    2,    1};
    if (body.size()) {
        bytes[0] = 0xA2;
        bytes.push_back(1);
        bytes.insert(bytes.end(), body);
    }

    return bytes;
}

/** Compare the encoded header and body against their expected CBOR bytes. */
TEST(MessageCodec, EncodesResultQueriesAndStatusUpdates) {
    std::array<std::uint8_t, 16> output{};
    const auto check = [&](std::optional<std::size_t> written, std::vector<std::uint8_t> expected) {
        ASSERT_EQ(written, expected.size());
        EXPECT_TRUE(std::equal(expected.begin(), expected.end(), output.begin()));
    };

    check(encode(GetResult{1}, output), packet(MessageType::GetResult));
    check(encode(Acknowledge{1}, output), packet(MessageType::Acknowledge));
    check(encode(Progress{1, hop::provisioning::ProgressStage::Connecting}, output),
          packet(MessageType::Progress, {0xA1, 0, 1}));
    check(encode(Result{1, std::nullopt}, output), packet(MessageType::Result, {0xA1, 0, 0xF5}));
    check(encode(Result{1, ResultCode{0}}, output),
          packet(MessageType::Result, {0xA2, 0, 0xF4, 1, 0}));
    check(encode(Result{1, ResultCode{7}}, output),
          packet(MessageType::Result, {0xA2, 0, 0xF4, 1, 7}));
    check(encode(Error{1, hop::provisioning::ErrorCode::UnknownAttempt}, output),
          packet(MessageType::Error, {0xA1, 0, 6}));
}

/** Each wire request is valid only on the daemon side. */
TEST(MessageCodec, DecodesRequestsOnlyAsRequests) {
    auto query = packet(MessageType::GetResult);
    const auto ack = packet(MessageType::Acknowledge);

    EXPECT_EQ(decode_request(query), Request{GetResult{1}});
    EXPECT_EQ(decode_request(ack), Request{Acknowledge{1}});
    EXPECT_FALSE(decode_reply(query));
    EXPECT_FALSE(decode_reply(ack));

    query.push_back(0);
    EXPECT_FALSE(decode_request(query));
}

/** Each wire reply is valid only on the configurator side. */
TEST(MessageCodec, DecodesRepliesOnlyAsReplies) {
    const auto check = [](const std::vector<std::uint8_t>& input, const Reply& expected) {
        EXPECT_EQ(decode_reply(input), expected);
        EXPECT_FALSE(decode_request(input));
    };

    check(packet(MessageType::Accepted), Accepted{1});
    check(packet(MessageType::Progress, {0xA1, 0, 1}), Progress{1, ProgressStage::Connecting});
    check(packet(MessageType::Result, {0xA1, 0, 0xF5}), Result{1, std::nullopt});
    check(packet(MessageType::Result, {0xA2, 0, 0xF4, 1, 7}), Result{1, ResultCode{7}});
    check(packet(MessageType::Error, {0xA1, 0, 6}), Error{1, ErrorCode::UnknownAttempt});
}

/** Check the mode discriminator and preserve embedded zeros in the SSID. */
TEST(MessageCodec, RoundTripsConfigure) {
    using hop::wifi::PersonalAuth;
    using hop::wifi::PersonalSecurity;
    const auto check = [](PersonalSecurity mode, std::uint8_t mode_code) {
        const Configure request{1, {std::string{"A\0B", 3}, PersonalAuth{"testpass", mode}}};
        const auto expected = packet(MessageType::Configure,
                                     {0xA2, 0,    0x43, 'A', 0,   'B', 1,   0xA2, 1,   mode_code,
                                      2,    0x68, 't',  'e', 's', 't', 'p', 'a',  's', 's'});
        std::vector<std::uint8_t> output(expected.size());
        ASSERT_EQ(encode(request, output), expected.size());
        EXPECT_EQ(output, expected);
        EXPECT_EQ(decode_request(output), Request{request});
        EXPECT_FALSE(decode_reply(output));
    };

    check(PersonalSecurity::Wpa2Wpa3, 1);
    check(PersonalSecurity::Wpa3Only, 2);
}

/** Apply the passphrase policy before sending. */
TEST(MessageCodec, RejectsInvalidConfigure) {
    const Configure request{
        1, {"HOP", hop::wifi::PersonalAuth{"bad\npass", hop::wifi::PersonalSecurity::Wpa3Only}}};
    std::array<std::uint8_t, 64> output{};
    EXPECT_FALSE(encode(request, output));
}

/** Keep credentials valid when the transport reuses its buffer. */
TEST(MessageCodec, OwnsCredentials) {
    auto input =
        packet(MessageType::Configure, {0xA2, 0,    0x43, 'H', 'O', 'P', 1,   0xA2, 1,   1,
                                        2,    0x68, 't',  'e', 's', 't', 'p', 'a',  's', 's'});
    const auto decoded = decode_request(input);
    input.back() = '\n';
    const auto invalid = decode_request(input);
    ASSERT_TRUE(invalid);
    EXPECT_FALSE(std::get<Configure>(*invalid).is_valid());
    std::ranges::fill(input, 0);

    ASSERT_TRUE(decoded);
    const auto& credentials = std::get<Configure>(*decoded).credentials;
    EXPECT_EQ(credentials.ssid, "HOP");
    EXPECT_EQ(credentials.auth.passphrase.view(), "testpass");
}

/** Every valid request fits the request buffer, however long its fields are. */
TEST(MessageCodec, FitsTheLargestRequest) {
    constexpr AttemptId LARGEST_ID = std::numeric_limits<AttemptId>::max();
    const Configure request{
        LARGEST_ID,
        {std::string(hop::wifi::SSID_MAX_LENGTH, 'S'),
         hop::wifi::PersonalAuth{std::string(hop::wifi::WPA3_PASSPHRASE_MAX_LENGTH, 'p'),
                                 hop::wifi::PersonalSecurity::Wpa3Only}}};

    std::array<std::uint8_t, hop::provisioning::MAX_REQUEST_SIZE> output{};
    EXPECT_TRUE(encode(request, output));
}

/** The decoder enforces the passphrase lengths of both modes, not only the C++ checks. */
TEST(MessageCodec, ChecksPassphraseLength) {
    const auto with_passphrase = [](std::uint8_t mode, std::size_t length) {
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
    };

    EXPECT_FALSE(decode_request(with_passphrase(1, hop::wifi::WPA2_PASSPHRASE_MIN_LENGTH - 1)));
    EXPECT_TRUE(decode_request(with_passphrase(1, hop::wifi::WPA2_PASSPHRASE_MIN_LENGTH)));
    EXPECT_TRUE(decode_request(with_passphrase(1, hop::wifi::WPA2_PASSPHRASE_MAX_LENGTH)));
    EXPECT_FALSE(decode_request(with_passphrase(1, hop::wifi::WPA2_PASSPHRASE_MAX_LENGTH + 1)));
    EXPECT_TRUE(decode_request(with_passphrase(2, hop::wifi::WPA3_PASSPHRASE_MAX_LENGTH)));
    EXPECT_FALSE(decode_request(with_passphrase(2, hop::wifi::WPA3_PASSPHRASE_MAX_LENGTH + 1)));
}

/** Every reply fits the reply buffer, even with the largest attempt ID and code. */
TEST(MessageCodec, FitsTheLargestReply) {
    constexpr AttemptId LARGEST_ID = std::numeric_limits<AttemptId>::max();
    constexpr auto LARGEST_CODE = std::numeric_limits<std::uint64_t>::max();
    std::array<std::uint8_t, MAX_REPLY_SIZE> output{};
    EXPECT_TRUE(encode(Accepted{LARGEST_ID}, output));
    EXPECT_TRUE(encode(Progress{LARGEST_ID, ProgressStage{LARGEST_CODE}}, output));
    EXPECT_TRUE(encode(Result{LARGEST_ID, ResultCode{LARGEST_CODE}}, output));
    EXPECT_TRUE(encode(Error{LARGEST_ID, ErrorCode{LARGEST_CODE}}, output));
}

/** Request and Reply exclude all message types from the opposite direction. */
static_assert(!std::is_constructible_v<Request, Accepted>);
static_assert(!std::is_constructible_v<Request, Progress>);
static_assert(!std::is_constructible_v<Request, Result>);
static_assert(!std::is_constructible_v<Request, Error>);
static_assert(!std::is_constructible_v<Reply, Configure>);
static_assert(!std::is_constructible_v<Reply, GetResult>);
static_assert(!std::is_constructible_v<Reply, Acknowledge>);

} // namespace
