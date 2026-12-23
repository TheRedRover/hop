#include "wifi/profile_settings.hpp"
#include "systemd/handle.hpp"
#include <gtest/gtest.h>
#include <map>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

namespace {

using hop::daemon::systemd::BusMessage;
using hop::daemon::systemd::Handle;
using hop::daemon::wifi::append_profile_settings;
using hop::daemon::wifi::read_owner_mark;
using hop::wifi::PersonalSecurity;
using hop::wifi::WifiCredentials;

/** Setting values by group and key. Booleans read as "true" or "false", byte arrays as text. */
using Settings = std::map<std::string, std::map<std::string, std::string>>;

constexpr sd_id128_t UUID =
    SD_ID128_MAKE(12, 34, 56, 78, 9a, bc, 4e, f0, 92, 34, 56, 78, 9a, bc, de, f0);
constexpr std::string_view UUID_TEXT = "12345678-9abc-4ef0-9234-56789abcdef0";

/** Read one variant value as text. */
std::string read_value(sd_bus_message* message) {
    char type            = 0;
    const char* contents = nullptr;
    EXPECT_GE(sd_bus_message_peek_type(message, &type, &contents), 0);
    EXPECT_GE(sd_bus_message_enter_container(message, 'v', contents), 0);

    const std::string_view signature = contents;
    std::string value;
    if (signature == "s") {
        const char* text = nullptr;
        EXPECT_GE(sd_bus_message_read(message, "s", &text), 0);
        value = text;
    } else if (signature == "b") {
        int flag = 0;
        EXPECT_GE(sd_bus_message_read(message, "b", &flag), 0);
        value = flag != 0 ? "true" : "false";
    } else if (signature == "a{ss}") {
        const char* key  = nullptr;
        const char* text = nullptr;
        EXPECT_GE(sd_bus_message_enter_container(message, 'a', "{ss}"), 0);
        while (sd_bus_message_read(message, "{ss}", &key, &text) > 0) {
            value += std::string(key) + '=' + text;
        }

        EXPECT_GE(sd_bus_message_exit_container(message), 0);
    } else if (signature == "ay") {
        const void* bytes = nullptr;
        size_t size       = 0;
        EXPECT_GE(sd_bus_message_read_array(message, 'y', &bytes, &size), 0);
        value.assign(static_cast<const char*>(bytes), size);
    } else {
        ADD_FAILURE() << "unexpected type " << signature;
    }

    EXPECT_GE(sd_bus_message_exit_container(message), 0);
    return value;
}

/** A bus on one end of a socket pair: sd-bus builds messages only on a started bus. */
class TestBus {
  public:
    TestBus() {
        int fds[2];
        EXPECT_EQ(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds), 0);
        m_peer = fds[1];
        EXPECT_GE(sd_bus_new(m_bus.reset_and_get_address()), 0);
        EXPECT_GE(sd_bus_set_fd(m_bus.get(), fds[0], fds[0]), 0);
        EXPECT_GE(sd_bus_start(m_bus.get()), 0);
    }

    ~TestBus() {
        m_bus.reset();
        close(m_peer);
    }

    TestBus(const TestBus&)            = delete;
    TestBus& operator=(const TestBus&) = delete;

    /** Create an empty method call for a test to fill. */
    void new_message(BusMessage& message) {
        EXPECT_GE(sd_bus_message_new_method_call(m_bus.get(), message.reset_and_get_address(),
                                                 "org.example", "/", "org.example", "Call"),
                  0);
    }

  private:
    // The peer never answers the authentication, so flushing on close, as Bus does, would
    // wait forever.
    Handle<sd_bus*, sd_bus_close_unref> m_bus;
    int m_peer = -1;
};

/** Seal a built message, so it reads like a received one. */
void seal(sd_bus_message* message) {
    EXPECT_GE(sd_bus_message_seal(message, 1, 0), 0);
    EXPECT_GE(sd_bus_message_rewind(message, 1), 0);
}

/** Seal settings that a test appended and look for the owner mark in them. */
bool has_owner_mark(sd_bus_message* settings) {
    seal(settings);
    bool marked = false;
    EXPECT_EQ(read_owner_mark(settings, marked), 0);
    return marked;
}

/** Build the settings, seal the message, and read them back. */
Settings build(const WifiCredentials& credentials) {
    TestBus bus;
    BusMessage message;
    bus.new_message(message);
    EXPECT_GE(append_profile_settings(message.get(), credentials, UUID), 0);
    seal(message.get());

    Settings settings;
    sd_bus_message* reader = message.get();
    EXPECT_GE(sd_bus_message_enter_container(reader, 'a', "{sa{sv}}"), 0);
    while (sd_bus_message_enter_container(reader, 'e', "sa{sv}") > 0) {
        const char* group = nullptr;
        EXPECT_GE(sd_bus_message_read(reader, "s", &group), 0);
        EXPECT_GE(sd_bus_message_enter_container(reader, 'a', "{sv}"), 0);

        while (sd_bus_message_enter_container(reader, 'e', "sv") > 0) {
            const char* key = nullptr;
            EXPECT_GE(sd_bus_message_read(reader, "s", &key), 0);
            settings[group][key] = read_value(reader);
            EXPECT_GE(sd_bus_message_exit_container(reader), 0);
        }

        EXPECT_GE(sd_bus_message_exit_container(reader), 0);
        EXPECT_GE(sd_bus_message_exit_container(reader), 0);
    }

    return settings;
}

/** Credentials for a network that accepts WPA2 and WPA3 clients. */
WifiCredentials network(std::string ssid) {
    return {std::move(ssid), "passphrase", PersonalSecurity::Wpa2Wpa3};
}

TEST(ProfileSettings, DescribesWifiProfile) {
    const Settings settings = build(network("hop-dev"));

    EXPECT_EQ(settings.at("connection").at("type"), "802-11-wireless");
    EXPECT_EQ(settings.at("connection").at("uuid"), UUID_TEXT);
    EXPECT_EQ(settings.at("connection").at("id"), "hop-dev");
    EXPECT_EQ(settings.at("802-11-wireless").at("ssid"), "hop-dev");
    EXPECT_EQ(settings.at("802-11-wireless").at("mode"), "infrastructure");
    EXPECT_EQ(settings.at("802-11-wireless-security").at("psk"), "passphrase");
}

/** Activation must not succeed without an IPv4 address. */
TEST(ProfileSettings, RequiresIpv4) {
    const Settings settings = build(network("hop-dev"));

    EXPECT_EQ(settings.at("ipv4").at("method"), "auto");
    EXPECT_EQ(settings.at("ipv4").at("may-fail"), "false");
}

/** Mixed mode joins WPA2 and transition networks; WPA3-only needs SAE. */
TEST(ProfileSettings, SelectsKeyManagement) {
    const WifiCredentials mixed{"net", "passphrase", PersonalSecurity::Wpa2Wpa3};
    const WifiCredentials wpa3{"net", "passphrase", PersonalSecurity::Wpa3Only};

    EXPECT_EQ(build(mixed).at("802-11-wireless-security").at("key-mgmt"), "wpa-psk");
    EXPECT_EQ(build(wpa3).at("802-11-wireless-security").at("key-mgmt"), "sae");
}

TEST(ProfileSettings, NamesTheProfileAfterAUnicodeSsid) {
    const Settings settings = build(network("Кафе"));

    EXPECT_EQ(settings.at("connection").at("id"), "Кафе");
}

/** D-Bus strings take only UTF-8 without zero bytes, but an SSID may hold any bytes. */
TEST(ProfileSettings, NamesTheProfileByUuidForAnSsidThatIsNotText) {
    for (const std::string& ssid : {std::string("caf\xE9"), std::string("a\0b", 3)}) {
        const Settings settings = build(network(ssid));

        EXPECT_EQ(settings.at("connection").at("id"), "HOP " + std::string(UUID_TEXT));
        EXPECT_EQ(settings.at("802-11-wireless").at("ssid"), ssid);
    }
}

/** A restarted daemon finds its own leftover profiles by this mark. */
TEST(ProfileSettings, MarksTheProfileAsCreatedByHopd) {
    const Settings settings = build(network("hop-dev"));

    EXPECT_EQ(settings.at("user").at("data"), "hop.owner=hopd");
}

/** The cleanup must recognise what append_profile_settings writes. */
TEST(ProfileSettings, FindsItsOwnMark) {
    TestBus bus;
    BusMessage message;
    bus.new_message(message);
    ASSERT_GE(append_profile_settings(message.get(), network("hop-dev"), UUID), 0);

    EXPECT_TRUE(has_owner_mark(message.get()));
}

/** A profile that another tool created must survive the cleanup. */
TEST(ProfileSettings, IgnoresAnotherOwner) {
    TestBus bus;
    BusMessage message;
    bus.new_message(message);
    ASSERT_GE(sd_bus_message_append(message.get(), "a{sa{sv}}", 2,              //
                                    "connection", 1, "id", "s", "Office",       //
                                    "user", 1, "data", "a{ss}", 2, "note", "x", //
                                    "hop.owner", "nmcli"),
              0);

    EXPECT_FALSE(has_owner_mark(message.get()));
}

TEST(ProfileSettings, IgnoresAProfileWithoutUserData) {
    TestBus bus;
    BusMessage message;
    bus.new_message(message);
    ASSERT_GE(sd_bus_message_append(message.get(), "a{sa{sv}}", 1, //
                                    "connection", 1, "id", "s", "Office"),
              0);

    EXPECT_FALSE(has_owner_mark(message.get()));
}

} // namespace
