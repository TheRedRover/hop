#include "wifi/profile_settings.hpp"
#include <gtest/gtest.h>
#include <map>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

using hop::daemon::wifi::append_profile_settings;
using hop::daemon::wifi::ConnectionUuid;
using hop::daemon::wifi::has_owner_mark;
using hop::wifi::PersonalAuth;
using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;

namespace {

/** Setting values by group and key. Booleans read as "true" or "false", byte arrays as text. */
using Settings = std::map<std::string, std::map<std::string, std::string>>;

constexpr ConnectionUuid UUID{0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf0,
                              0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf0};

/** Read one variant value as text. */
std::string read_value(sd_bus_message* message) {
    char type = 0;
    const char* contents = nullptr;
    EXPECT_GE(sd_bus_message_peek_type(message, &type, &contents), 0);
    EXPECT_GE(sd_bus_message_enter_container(message, 'v', contents), 0);

    std::string value;
    if (std::string_view(contents) == "s") {
        const char* text = nullptr;
        EXPECT_GE(sd_bus_message_read(message, "s", &text), 0);
        value = text;
    } else if (std::string_view(contents) == "b") {
        int flag = 0;
        EXPECT_GE(sd_bus_message_read(message, "b", &flag), 0);
        value = flag ? "true" : "false";
    } else if (std::string_view(contents) == "a{ss}") {
        const char* key = nullptr;
        const char* text = nullptr;
        EXPECT_GE(sd_bus_message_enter_container(message, 'a', "{ss}"), 0);
        while (sd_bus_message_read(message, "{ss}", &key, &text) > 0) {
            value += std::string(key) + '=' + text;
        }
        EXPECT_GE(sd_bus_message_exit_container(message), 0);
    } else if (std::string_view(contents) == "ay") {
        const void* bytes = nullptr;
        size_t size = 0;
        EXPECT_GE(sd_bus_message_read_array(message, 'y', &bytes, &size), 0);
        value.assign(static_cast<const char*>(bytes), size);
    } else {
        ADD_FAILURE() << "unexpected type " << contents;
    }

    EXPECT_GE(sd_bus_message_exit_container(message), 0);
    return value;
}

/** A bus on one end of a socket pair, because messages need a bus past its initial state. */
class TestBus {
  public:
    TestBus() {
        int fds[2];
        EXPECT_EQ(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds), 0);
        m_peer = fds[1];
        EXPECT_GE(sd_bus_new(&m_bus), 0);
        EXPECT_GE(sd_bus_set_fd(m_bus, fds[0], fds[0]), 0);
        EXPECT_GE(sd_bus_start(m_bus), 0);
    }

    ~TestBus() {
        sd_bus_close_unref(m_bus);
        close(m_peer);
    }

    TestBus(const TestBus&) = delete;
    TestBus& operator=(const TestBus&) = delete;

    /** Create an empty method call for a test to fill. */
    sd_bus_message* new_message() {
        sd_bus_message* message = nullptr;
        EXPECT_GE(sd_bus_message_new_method_call(m_bus, &message, "org.example", "/", "org.example",
                                                 "Call"),
                  0);
        return message;
    }

  private:
    sd_bus* m_bus = nullptr;
    int m_peer = -1;
};

/** Seal a filled message and rewind it, so it reads like a received one. */
void seal(sd_bus_message* message) {
    EXPECT_GE(sd_bus_message_seal(message, 1, 0), 0);
    EXPECT_GE(sd_bus_message_rewind(message, 1), 0);
}

/** Build the settings in a sealed message and read them back. */
Settings build(const WifiCredentials& credentials) {
    TestBus bus;
    sd_bus_message* message = bus.new_message();
    EXPECT_GE(append_profile_settings(message, credentials, UUID), 0);
    seal(message);

    Settings settings;
    EXPECT_GE(sd_bus_message_enter_container(message, 'a', "{sa{sv}}"), 0);
    while (sd_bus_message_enter_container(message, 'e', "sa{sv}") > 0) {
        const char* group = nullptr;
        EXPECT_GE(sd_bus_message_read(message, "s", &group), 0);
        EXPECT_GE(sd_bus_message_enter_container(message, 'a', "{sv}"), 0);

        while (sd_bus_message_enter_container(message, 'e', "sv") > 0) {
            const char* key = nullptr;
            EXPECT_GE(sd_bus_message_read(message, "s", &key), 0);
            settings[group][key] = read_value(message);
            EXPECT_GE(sd_bus_message_exit_container(message), 0);
        }

        EXPECT_GE(sd_bus_message_exit_container(message), 0);
        EXPECT_GE(sd_bus_message_exit_container(message), 0);
    }

    sd_bus_message_unref(message);
    return settings;
}

} // namespace

/** Describe an infrastructure Wi-Fi profile with the daemon's UUID. */
TEST(ProfileSettings, DescribesWifiProfile) {
    const Settings settings =
        build({"hop-dev", PersonalAuth("passphrase", PersonalSecurity::Wpa2Wpa3)});

    EXPECT_EQ(settings.at("connection").at("type"), "802-11-wireless");
    EXPECT_EQ(settings.at("connection").at("uuid"), "12345678-9abc-def0-1234-56789abcdef0");
    EXPECT_EQ(settings.at("connection").at("id"), "hop-dev");
    EXPECT_EQ(settings.at("802-11-wireless").at("ssid"), "hop-dev");
    EXPECT_EQ(settings.at("802-11-wireless").at("mode"), "infrastructure");
    EXPECT_EQ(settings.at("802-11-wireless-security").at("psk"), "passphrase");
}

/** Activation must not succeed without an IPv4 address. */
TEST(ProfileSettings, RequiresIpv4) {
    const Settings settings =
        build({"hop-dev", PersonalAuth("passphrase", PersonalSecurity::Wpa2Wpa3)});

    EXPECT_EQ(settings.at("ipv4").at("method"), "auto");
    EXPECT_EQ(settings.at("ipv4").at("may-fail"), "false");
}

/** Compatible mode joins WPA2 and transition networks; WPA3-only needs SAE. */
TEST(ProfileSettings, SelectsKeyManagement) {
    EXPECT_EQ(build({"net", PersonalAuth("passphrase", PersonalSecurity::Wpa2Wpa3)})
                  .at("802-11-wireless-security")
                  .at("key-mgmt"),
              "wpa-psk");
    EXPECT_EQ(build({"net", PersonalAuth("passphrase", PersonalSecurity::Wpa3Only)})
                  .at("802-11-wireless-security")
                  .at("key-mgmt"),
              "sae");
}

/** D-Bus strings take only UTF-8 without zero bytes, but an SSID may hold any bytes. */
TEST(ProfileSettings, NamesTheProfileByUuidForAnSsidThatIsNotText) {
    for (const std::string ssid : {std::string("caf\xE9"), std::string("a\0b", 3)}) {
        const Settings settings =
            build({ssid, PersonalAuth("passphrase", PersonalSecurity::Wpa2Wpa3)});

        EXPECT_EQ(settings.at("connection").at("id"), "HOP 12345678-9abc-def0-1234-56789abcdef0");
        EXPECT_EQ(settings.at("802-11-wireless").at("ssid"), ssid);
    }
}

/** A restarted daemon finds its own candidates by this mark. */
TEST(ProfileSettings, MarksTheProfileAsCreatedByHopd) {
    const Settings settings =
        build({"hop-dev", PersonalAuth("passphrase", PersonalSecurity::Wpa2Wpa3)});

    EXPECT_EQ(settings.at("user").at("data"), "hop.owner=hopd");
}

/** Profiles of other owners must survive the startup cleanup. */
TEST(ProfileSettings, RecognisesOnlyTheOwnerMark) {
    TestBus bus;

    sd_bus_message* ours = bus.new_message();
    EXPECT_GE(append_profile_settings(
                  ours, {"hop-dev", PersonalAuth("passphrase", PersonalSecurity::Wpa2Wpa3)}, UUID),
              0);
    seal(ours);
    EXPECT_EQ(has_owner_mark(ours), 1);
    sd_bus_message_unref(ours);

    sd_bus_message* other = bus.new_message();
    EXPECT_GE(sd_bus_message_append(other, "a{sa{sv}}", 2,                //
                                    "connection", 1, "id", "s", "office", //
                                    "user", 1, "data", "a{ss}", 1, "other.owner", "hopd"),
              0);
    seal(other);
    EXPECT_EQ(has_owner_mark(other), 0);
    sd_bus_message_unref(other);
}
