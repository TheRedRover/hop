#include "hop/provisioning/message_codec.hpp"
#include "hop_decode.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <gtest/gtest.h>
#include <limits>
#include <string>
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
    EXPECT_TRUE(hop::provisioning::decode(ACCEPTED_42).has_value());
    EXPECT_FALSE(hop::provisioning::decode(input).has_value());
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
    check(encode(Progress{1, hop::provisioning::ProgressStage::CleaningUp}, output),
          packet(MessageType::Progress, {0xA1, 0, 3}));
    check(encode(Result{1, std::nullopt}, output), packet(MessageType::Result, {0xA1, 0, 0xF5}));
    check(encode(Result{1, ResultCode{0}}, output),
          packet(MessageType::Result, {0xA2, 0, 0xF4, 1, 0}));
    check(encode(Result{1, ResultCode{7}}, output),
          packet(MessageType::Result, {0xA2, 0, 0xF4, 1, 7}));
    check(encode(Error{1, hop::provisioning::ErrorCode::StorageWriteFailed}, output),
          packet(MessageType::Error, {0xA1, 0, 5}));
}

/** The generated decoder must agree with the C++ message codes. */
TEST(MessageCodec, MatchesSchema) {
    auto accepted_message = decode(packet(MessageType::Accepted));
    auto progress_message = decode(packet(MessageType::Progress, {0xA1, 0, 3}));
    auto success = decode(packet(MessageType::Result, {0xA1, 0, 0xF5}));
    auto failure = decode(packet(MessageType::Result, {0xA2, 0, 0xF4, 1, 7}));
    auto query = decode(packet(MessageType::GetResult));
    auto ack = decode(packet(MessageType::Acknowledge));
    auto error_message = decode(packet(MessageType::Error, {0xA1, 0, 5}));

    ASSERT_TRUE(accepted_message && progress_message && success && failure && query && ack &&
                error_message);
    EXPECT_EQ(std::get<Accepted>(*accepted_message).attempt_id, 1u);
    EXPECT_EQ(std::get<Progress>(*progress_message).stage,
              hop::provisioning::ProgressStage::CleaningUp);
    EXPECT_FALSE(std::get<Result>(*success).error_code);
    EXPECT_EQ(std::get<Result>(*failure).error_code, ResultCode{7});
    EXPECT_EQ(std::get<GetResult>(*query).attempt_id, 1u);
    EXPECT_EQ(std::get<Acknowledge>(*ack).attempt_id, 1u);
    EXPECT_EQ(std::get<Error>(*error_message).code,
              hop::provisioning::ErrorCode::StorageWriteFailed);
}

/** Check the mode discriminator and preserve embedded zeros in the SSID. */
TEST(MessageCodec, EncodesConfigure) {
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
    const auto decoded = decode(input);
    input.back() = '\n';
    const auto invalid = decode(input);
    ASSERT_TRUE(invalid);
    EXPECT_FALSE(std::get<Configure>(*invalid).is_valid());
    std::ranges::fill(input, 0);

    ASSERT_TRUE(decoded);
    const auto& credentials = std::get<Configure>(*decoded).credentials;
    EXPECT_EQ(credentials.ssid, "HOP");
    EXPECT_EQ(std::get<hop::wifi::PersonalAuth>(credentials.auth).passphrase.view(), "testpass");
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
    EXPECT_TRUE(encode(Message(request), output));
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

    EXPECT_FALSE(decode(with_passphrase(1, hop::wifi::WPA2_PASSPHRASE_MIN_LENGTH - 1)));
    EXPECT_TRUE(decode(with_passphrase(1, hop::wifi::WPA2_PASSPHRASE_MIN_LENGTH)));
    EXPECT_TRUE(decode(with_passphrase(1, hop::wifi::WPA2_PASSPHRASE_MAX_LENGTH)));
    EXPECT_FALSE(decode(with_passphrase(1, hop::wifi::WPA2_PASSPHRASE_MAX_LENGTH + 1)));
    EXPECT_TRUE(decode(with_passphrase(2, hop::wifi::WPA3_PASSPHRASE_MAX_LENGTH)));
    EXPECT_FALSE(decode(with_passphrase(2, hop::wifi::WPA3_PASSPHRASE_MAX_LENGTH + 1)));
}

/** Every reply fits the reply buffer, even with the largest attempt ID and code. */
TEST(MessageCodec, FitsTheLargestReply) {
    constexpr AttemptId LARGEST_ID = std::numeric_limits<AttemptId>::max();
    constexpr auto LARGEST_CODE = std::numeric_limits<std::uint64_t>::max();
    const std::array<Message, 4> replies{
        Accepted{LARGEST_ID},
        Progress{LARGEST_ID, static_cast<hop::provisioning::ProgressStage>(LARGEST_CODE)},
        Result{LARGEST_ID, static_cast<hop::provisioning::ResultCode>(LARGEST_CODE)},
        Error{LARGEST_ID, static_cast<hop::provisioning::ErrorCode>(LARGEST_CODE)},
    };

    for (const Message& reply : replies) {
        std::array<std::uint8_t, hop::provisioning::MAX_REPLY_SIZE> output{};
        EXPECT_TRUE(encode(reply, output));
    }
}

/** The configurator sends only requests, and the device only replies. */
TEST(MessageCodec, TellsRequestsFromReplies) {
    using hop::provisioning::is_reply;
    using hop::provisioning::is_request;

    for (const Message& request : {Message(GetResult{1}), Message(Acknowledge{1})}) {
        EXPECT_TRUE(is_request(request));
        EXPECT_FALSE(is_reply(request));
    }

    for (const Message& reply : {Message(Accepted{1}), Message(Error{1, {}})}) {
        EXPECT_TRUE(is_reply(reply));
        EXPECT_FALSE(is_request(reply));
    }
}

} // namespace
