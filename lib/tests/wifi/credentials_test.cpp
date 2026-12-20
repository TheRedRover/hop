#include "hop/wifi/credentials.hpp"
#include <gtest/gtest.h>
#include <string>
#include <type_traits>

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
    auth.passphrase += 'a';
    EXPECT_TRUE(hop::wifi::is_valid_credentials(credentials));
    auth.passphrase = std::string(63, 'a');
    EXPECT_TRUE(hop::wifi::is_valid_credentials(credentials));
    auth.passphrase += 'a';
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
