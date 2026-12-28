#include "hop/wifi/credentials.hpp"
#include <cerrno>
#include <fcntl.h>
#include <gtest/gtest.h>
#include <string>
#include <type_traits>
#include <unistd.h>

namespace {

using hop::wifi::is_valid_credentials;
using hop::wifi::Passphrase;
using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;

static_assert(hop::wifi::is_valid_ssid("HOP"));
static_assert(!hop::wifi::is_valid_ssid(""));
static_assert(hop::wifi::is_valid_wpa2_passphrase("12345678"));
static_assert(!hop::wifi::is_valid_wpa2_passphrase("1234567"));
static_assert(hop::wifi::is_valid_wpa3_passphrase("1234567"));
static_assert(!hop::wifi::is_valid_wpa3_passphrase(""));

// The security mode is always an explicit choice.
static_assert(!std::is_default_constructible_v<WifiCredentials>);

constexpr auto WPA2 = PersonalSecurity::Wpa2Wpa3;
constexpr auto WPA3 = PersonalSecurity::Wpa3Only;

/** Accept SSIDs of 1 to 32 bytes. */
TEST(WifiCredentials, ChecksSsidLength) {
    EXPECT_FALSE(is_valid_credentials({"", "test-pass", WPA2}));
    EXPECT_TRUE(is_valid_credentials({"A", "test-pass", WPA2}));
    EXPECT_TRUE(is_valid_credentials({std::string(32, 'A'), "test-pass", WPA2}));
    EXPECT_FALSE(is_valid_credentials({std::string(33, 'A'), "test-pass", WPA2}));
}

/** An SSID is raw bytes, so UTF-8, invalid UTF-8 and zero bytes all pass. */
TEST(WifiCredentials, AcceptsAnySsidBytes) {
    using namespace std::string_literals;
    EXPECT_TRUE(is_valid_credentials({"Café", "test-pass", WPA2}));
    EXPECT_TRUE(is_valid_credentials({"カフェ", "test-pass", WPA2}));
    EXPECT_TRUE(is_valid_credentials({"Home 🏠", "test-pass", WPA2}));
    EXPECT_TRUE(is_valid_credentials({"\xFF\xC3"s, "test-pass", WPA2}));
    EXPECT_TRUE(is_valid_credentials({"A\0B"s, "test-pass", WPA2}));
}

/** Accept WPA2 passphrases of 8 to 63 characters, which also rejects 64-digit hex keys. */
TEST(WifiCredentials, ChecksWpa2Passphrase) {
    EXPECT_FALSE(is_valid_credentials({"HOP", std::string(7, 'a'), WPA2}));
    EXPECT_TRUE(is_valid_credentials({"HOP", std::string(8, 'a'), WPA2}));
    EXPECT_TRUE(is_valid_credentials({"HOP", std::string(63, 'a'), WPA2}));
    EXPECT_FALSE(is_valid_credentials({"HOP", std::string(64, 'a'), WPA2}));
}

/** Keep the WPA2 length limits out of WPA3-only mode. */
TEST(WifiCredentials, ChecksWpa3Passphrase) {
    const auto longest = hop::wifi::WPA3_PASSPHRASE_MAX_LENGTH;
    EXPECT_FALSE(is_valid_credentials({"HOP", "", WPA3}));
    EXPECT_TRUE(is_valid_credentials({"HOP", "short", WPA3}));
    EXPECT_TRUE(is_valid_credentials({"HOP", std::string(longest, 'z'), WPA3}));
    EXPECT_FALSE(is_valid_credentials({"HOP", std::string(longest + 1, 'z'), WPA3}));
    EXPECT_FALSE(is_valid_credentials({"HOP", "bad\npass", WPA3}));
}

/** Accept space and tilde but reject control characters. */
TEST(WifiCredentials, ChecksPrintableText) {
    EXPECT_TRUE(is_valid_credentials({"HOP", " abcdef~", WPA2}));
    EXPECT_FALSE(is_valid_credentials({"HOP", "\037abcdef~", WPA2}));
    EXPECT_FALSE(is_valid_credentials({"HOP", " abcdef\x7F", WPA2}));
}

/** Accept any language and emoji, counting the limits in bytes. */
TEST(WifiCredentials, AcceptsUtf8Passphrase) {
    EXPECT_TRUE(is_valid_credentials({"HOP", "pässwörd", WPA2}));
    EXPECT_TRUE(is_valid_credentials({"HOP", "パスワード123", WPA2}));
    EXPECT_TRUE(is_valid_credentials({"HOP", "secret-🔑", WPA3}));

    // Seven characters take eight bytes, which WPA2 accepts.
    EXPECT_TRUE(is_valid_credentials({"HOP", "abcdefé", WPA2}));
    // Thirty-two emoji take 128 bytes, the WPA3 limit.
    std::string emoji;
    for (int count = 0; count < 32; ++count) {
        emoji += "🔑";
    }

    EXPECT_TRUE(is_valid_credentials({"HOP", emoji, WPA3}));
    EXPECT_FALSE(is_valid_credentials({"HOP", emoji + "a", WPA3}));
}

/** Reject bytes that are not UTF-8, which NetworkManager could not receive. */
TEST(WifiCredentials, RejectsInvalidUtf8Passphrase) {
    EXPECT_FALSE(is_valid_credentials({"HOP", "pass\xFFword", WPA3}));
}

/** Keep the text, followed by a zero byte for C APIs. */
TEST(Passphrase, KeepsTheText) {
    const Passphrase passphrase("test-pass");

    EXPECT_EQ(passphrase.view(), "test-pass");
    EXPECT_STREQ(passphrase.c_str(), "test-pass");
    EXPECT_EQ(Passphrase(passphrase), passphrase);
}

/** Text past the limit is cut one byte too long, so it can never pass validation. */
TEST(Passphrase, CutsTextPastTheLimit) {
    const WifiCredentials credentials{"HOP", std::string(1000, 'a'), WPA3};

    EXPECT_EQ(credentials.passphrase.view().size(), Passphrase::CAPACITY);
    EXPECT_FALSE(is_valid_credentials(credentials));
}

/** A pipe keeps the input synthetic and allows a partial nonblocking read. */
class PassphraseInput : public testing::Test {
  protected:
    void SetUp() override {
        ASSERT_EQ(pipe(m_fds), 0);
        ASSERT_EQ(fcntl(m_fds[0], F_SETFL, O_NONBLOCK), 0);
    }

    void TearDown() override {
        close(m_fds[0]);
        if (m_fds[1] >= 0) {
            close(m_fds[1]);
        }
    }

    /** Write the input to the pipe. */
    void feed(std::string_view input) {
        ASSERT_EQ(write(m_fds[1], input.data(), input.size()), static_cast<ssize_t>(input.size()));
    }

    /** Close the writing end so that the reader sees the end of input. */
    void end_input() {
        close(m_fds[1]);
        m_fds[1] = -1;
    }

    int m_fds[2]{-1, -1};
    int m_error = 0;
};

/** A read error discards the bytes read so far instead of returning half a passphrase. */
TEST_F(PassphraseInput, RejectsPartialInputOnReadError) {
    feed("12345678");
    EXPECT_FALSE(Passphrase::read_line(m_fds[0], m_error).has_value());
    EXPECT_EQ(m_error, -EAGAIN);
}

/** Stop at the newline, and accept a last line that has none. */
TEST_F(PassphraseInput, ReadsOneLineAtATime) {
    feed(std::string(128, 'x') + "\nlast");
    end_input();

    const auto first = Passphrase::read_line(m_fds[0], m_error);
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(first->view(), std::string(128, 'x'));
    EXPECT_EQ(first->c_str()[128], '\0');

    const auto last = Passphrase::read_line(m_fds[0], m_error);
    ASSERT_TRUE(last.has_value());
    EXPECT_EQ(last->view(), "last");
    EXPECT_EQ(m_error, 0);
}

/** A line longer than any valid passphrase is an error, not a cut passphrase. */
TEST_F(PassphraseInput, RejectsOverlongLine) {
    feed(std::string(129, 'x'));
    EXPECT_FALSE(Passphrase::read_line(m_fds[0], m_error).has_value());
    EXPECT_EQ(m_error, -EMSGSIZE);
}

/** Unknown security modes must never fall back to a supported mode. */
TEST(WifiCredentials, RejectsAnUnknownSecurityMode) {
    EXPECT_FALSE(is_valid_credentials({"Office", "test-pass", PersonalSecurity{99}}));
}

} // namespace
