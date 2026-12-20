#include "hop/wifi/credentials.hpp"
#include <cerrno>
#include <fcntl.h>
#include <gtest/gtest.h>
#include <string>
#include <type_traits>
#include <unistd.h>

using hop::wifi::Passphrase;
using hop::wifi::PersonalAuth;
using hop::wifi::PersonalSecurity;

static_assert(hop::wifi::is_valid_ssid("HOP"));
static_assert(!hop::wifi::is_valid_ssid(""));

static_assert(hop::wifi::is_valid_wpa2_passphrase("12345678"));
static_assert(!hop::wifi::is_valid_wpa2_passphrase("1234567"));
static_assert(hop::wifi::is_valid_wpa3_passphrase("1234567"));
static_assert(!hop::wifi::is_valid_wpa3_passphrase(""));

static_assert(!std::is_default_constructible_v<PersonalAuth>);
static_assert(!std::is_constructible_v<PersonalAuth, std::string>);

/** Preserve the explicitly selected security mode. */
TEST(WifiCredentials, PreservesSecurityMode) {
    const PersonalAuth auth{"test-pass", PersonalSecurity::Wpa3Only};
    EXPECT_EQ(auth.security, PersonalSecurity::Wpa3Only);
}

/** Accept SSIDs of 1 to 32 bytes. */
TEST(WifiCredentials, ChecksSsidLength) {
    hop::wifi::WifiCredentials credentials{"",
                                           PersonalAuth{"test-pass", PersonalSecurity::Wpa2Wpa3}};
    EXPECT_FALSE(hop::wifi::is_valid_credentials(credentials));
    credentials.ssid = "A";
    EXPECT_TRUE(hop::wifi::is_valid_credentials(credentials));
    credentials.ssid = std::string(32, 'A');
    EXPECT_TRUE(hop::wifi::is_valid_credentials(credentials));
    credentials.ssid += 'B';
    EXPECT_FALSE(hop::wifi::is_valid_credentials(credentials));
}

/** Accept passphrases of 8 to 63 characters and reject raw hex keys. */
TEST(WifiCredentials, ChecksPassphraseLength) {
    hop::wifi::WifiCredentials credentials{
        "HOP", PersonalAuth{std::string(7, 'a'), PersonalSecurity::Wpa2Wpa3}};
    auto& auth = std::get<PersonalAuth>(credentials.auth);
    EXPECT_FALSE(hop::wifi::is_valid_credentials(credentials));
    auth.passphrase = Passphrase(std::string(8, 'a'));
    EXPECT_TRUE(hop::wifi::is_valid_credentials(credentials));
    auth.passphrase = Passphrase(std::string(63, 'a'));
    EXPECT_TRUE(hop::wifi::is_valid_credentials(credentials));
    auth.passphrase = Passphrase(std::string(64, 'a'));
    EXPECT_FALSE(hop::wifi::is_valid_credentials(credentials));
}

/** Keep WPA2 length limits out of WPA3-only mode. */
TEST(WifiCredentials, ChecksWpa3Passphrase) {
    constexpr auto mode = PersonalSecurity::Wpa3Only;
    EXPECT_FALSE(hop::wifi::is_valid_credentials({"HOP", PersonalAuth{"", mode}}));
    EXPECT_TRUE(hop::wifi::is_valid_credentials({"HOP", PersonalAuth{"short", mode}}));
    EXPECT_TRUE(hop::wifi::is_valid_credentials({"HOP", PersonalAuth{std::string(64, 'z'), mode}}));
    EXPECT_TRUE(hop::wifi::is_valid_credentials(
        {"HOP", PersonalAuth{std::string(hop::wifi::WPA3_PASSPHRASE_MAX_LENGTH, 'z'), mode}}));
    EXPECT_FALSE(hop::wifi::is_valid_credentials(
        {"HOP", PersonalAuth{std::string(hop::wifi::WPA3_PASSPHRASE_MAX_LENGTH + 1, 'z'), mode}}));
    EXPECT_FALSE(hop::wifi::is_valid_credentials({"HOP", PersonalAuth{"bad\npass", mode}}));
}

/** Include space and tilde but reject control characters. */
TEST(WifiCredentials, ChecksPrintableAscii) {
    constexpr auto mode = PersonalSecurity::Wpa2Wpa3;
    EXPECT_TRUE(hop::wifi::is_valid_credentials({"HOP", PersonalAuth{" abcdef~", mode}}));
    EXPECT_FALSE(hop::wifi::is_valid_credentials({"HOP", PersonalAuth{"\037abcdef~", mode}}));
    EXPECT_FALSE(hop::wifi::is_valid_credentials({"HOP", PersonalAuth{" abcdef\x7F", mode}}));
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
    const Passphrase passphrase(std::string(1000, 'a'));

    EXPECT_EQ(passphrase.view().size(), hop::wifi::WPA3_PASSPHRASE_MAX_LENGTH + 1);
    EXPECT_FALSE(hop::wifi::is_valid_personal_auth(
        PersonalAuth(std::string(1000, 'a'), PersonalSecurity::Wpa3Only)));
}

/** A pipe keeps input synthetic and supports a partial nonblocking read. */
class PassphraseInput : public testing::Test {
  protected:
    void SetUp() override {
        ASSERT_EQ(pipe2(fds, O_NONBLOCK | O_CLOEXEC), 0);
    }

    void TearDown() override {
        close(fds[0]);
        if (fds[1] >= 0) {
            close(fds[1]);
        }
    }

    void feed(std::string_view input) {
        ASSERT_EQ(write(fds[1], input.data(), input.size()), static_cast<ssize_t>(input.size()));
    }

    int fds[2]{-1, -1};
    int error = 0;
};

TEST_F(PassphraseInput, RejectsPartialInputOnReadError) {
    feed("12345678");
    EXPECT_FALSE(Passphrase::read_line(fds[0], error));
    EXPECT_EQ(error, -EAGAIN);
}

TEST_F(PassphraseInput, StopsAtNewlineAndAcceptsFinalLineWithoutNewline) {
    feed(std::string(128, 'x') + "\nlast");
    close(fds[1]);
    fds[1] = -1;
    auto first = Passphrase::read_line(fds[0], error);
    ASSERT_TRUE(first);
    EXPECT_EQ(first->view(), std::string(128, 'x'));
    EXPECT_EQ(first->c_str()[128], '\0');
    auto last = Passphrase::read_line(fds[0], error);
    ASSERT_TRUE(last);
    EXPECT_EQ(last->view(), "last");
    EXPECT_EQ(error, 0);
}

TEST_F(PassphraseInput, RejectsOverlongLine) {
    feed(std::string(129, 'x'));
    EXPECT_FALSE(Passphrase::read_line(fds[0], error));
    EXPECT_EQ(error, -EMSGSIZE);
}
