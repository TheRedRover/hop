#include "storage/state_codec.hpp"
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {

using namespace hop::daemon::provisioning;
using namespace hop::daemon::storage;
using hop::daemon::wifi::ActivationId;
using hop::daemon::wifi::ConnectionUuid;
using hop::provisioning::ResultCode;

constexpr std::string_view UUID_TEXT = "550e8400-e29b-41d4-a716-446655440000";
constexpr ConnectionUuid UUID{0x55, 0x0e, 0x84, 0x00, 0xe2, 0x9b, 0x41, 0xd4,
                              0xa7, 0x16, 0x44, 0x66, 0x55, 0x44, 0x00, 0x00};

/** Encode a state into a string, or return an empty string on failure. */
std::string encode(const State& state) {
    state_codec::RecordBuffer buffer;
    const auto size = state_codec::encode(buffer, state);
    return size ? std::string(buffer.data(), *size) : std::string{};
}

/** Each state has exactly one record, and the record decodes back to it. */
TEST(StateCodec, RoundTripsEveryState) {
    const std::string starting = "HOP1 starting 42 " + std::string(UUID_TEXT) + "\n";
    const std::pair<State, std::string> cases[] = {
        {IdleState{}, "HOP1 idle\n"},
        {FailedState{42, ResultCode::AuthenticationFailed}, "HOP1 failed 42 2\n"},
        {StartingState{ActivationId{42, UUID}}, starting},
        {StartingState{{42, UUID}, ResultCode::Timeout},
         "HOP1 cleanup 42 " + std::string(UUID_TEXT) + " 5\n"},
        {ConfiguredState{0}, "HOP1 configured 0\n"},
        {CompletedState{18446744073709551615u}, "HOP1 completed 18446744073709551615\n"},
    };

    for (const auto& [state, record] : cases) {
        SCOPED_TRACE(record);
        EXPECT_EQ(encode(state), record);
        EXPECT_EQ(state_codec::decode(record), state);
    }
}

/** The longest record still fits the buffer. */
TEST(StateCodec, FitsLargestStartingRecord) {
    const auto record = encode(StartingState{ActivationId{18446744073709551615u, UUID}});
    EXPECT_EQ(record, "HOP1 starting 18446744073709551615 " + std::string(UUID_TEXT) + "\n");
}

/** Unknown result codes survive a restart unchanged. */
TEST(StateCodec, PreservesUnknownResultCode) {
    EXPECT_EQ(state_codec::decode("HOP1 failed 7 99\n"), (State{FailedState{7, ResultCode{99}}}));
}

/** A null UUID cannot identify a NetworkManager profile. */
TEST(StateCodec, RejectsNullProfileUuid) {
    EXPECT_EQ(encode(StartingState{ActivationId{42, ConnectionUuid{}}}), "");
    EXPECT_FALSE(state_codec::decode("HOP1 starting 42 00000000-0000-0000-0000-000000000000\n"));
}

/** Reject records from the previous format and unknown phases. */
TEST(StateCodec, RejectsOtherVersionsAndPhases) {
    for (const auto* record : {"HOP2 idle\n", "hop1 idle\n", "HOP1 accepted 42\n", "HOP1 unknown\n",
                               "HOP1 IDLE\n", "HOP1\n", "\n", ""}) {
        EXPECT_FALSE(state_codec::decode(record)) << record;
    }
}

/** Each phase has a fixed number of fields. */
TEST(StateCodec, RejectsWrongFieldCount) {
    const std::string uuid(UUID_TEXT);

    for (const auto& record : std::vector<std::string>{
             "HOP1 idle 1\n", "HOP1 failed 42\n", "HOP1 failed 42 2 3\n", "HOP1 configured\n",
             "HOP1 configured 42 43\n", "HOP1 completed\n", "HOP1 starting 42\n",
             "HOP1 starting " + uuid + "\n", "HOP1 starting 42 41 " + uuid + "\n"}) {
        EXPECT_FALSE(state_codec::decode(record)) << record;
    }
}

/** Accept only canonical fields separated by single spaces and one final newline. */
TEST(StateCodec, RejectsMalformedFields) {
    for (const auto& record : std::vector<std::string>{
             "HOP1 idle", "HOP1 idle \n", " HOP1 idle\n", "HOP1  idle\n", "HOP1\tidle\n",
             "HOP1 idle\r\n", "HOP1 idle\n\n", "HOP1 idle\nextra\n", "HOP1 configured +42\n",
             "HOP1 configured -1\n", "HOP1 configured 042\n", "HOP1 configured 42x\n",
             "HOP1 configured 18446744073709551616\n", "HOP1 failed 42 02\n",
             "HOP1 starting 42 550E8400-E29B-41D4-A716-446655440000\n",
             "HOP1 starting 42 550e8400e29b41d4a716446655440000\n",
             "HOP1 starting 42 550e8400-e29b-41d4-a716-44665544000z\n"}) {
        EXPECT_FALSE(state_codec::decode(record)) << record;
    }
}

} // namespace
