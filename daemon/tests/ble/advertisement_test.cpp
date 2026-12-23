#include "ble/advertisement.hpp"
#include "systemd/callback.hpp"
#include "systemd/handle.hpp"
#include <functional>
#include <gtest/gtest.h>
#include <memory>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>
#include <systemd/sd-id128.h>
#include <vector>

namespace {

using hop::daemon::ble::Advertisement;
using hop::daemon::systemd::bus_handler;
using hop::daemon::systemd::BusMessage;
using hop::daemon::systemd::BusSlot;
using hop::daemon::systemd::EventLoop;
using hop::daemon::systemd::Handle;
using hop::daemon::systemd::method_handler;

constexpr std::string_view LOCAL_NAME          = "HOP-A7F3B291";
constexpr std::string_view OBJECT_PATH         = "/hop/advertisement";
constexpr std::string_view INTERFACE           = "org.bluez.LEAdvertisement1";
constexpr std::string_view ADAPTER             = "org.bluez.Adapter1";
constexpr std::string_view ADVERTISING_MANAGER = "org.bluez.LEAdvertisingManager1";

/** An object that the fake BlueZ lists, with the interfaces it implements. */
struct FakeObject {
    std::string path;                    ///< Object path.
    std::vector<std::string> interfaces; ///< Interface names.
};

/** A bus that closes without flushing, because the peer may be gone already. */
using TestBus = Handle<sd_bus*, sd_bus_close_unref>;

/**
 * Plays BlueZ for an advertisement on the other end of a private bus. Both ends run on one
 * event loop in the test thread, which works only because the advertisement makes no blocking
 * call.
 */
class AdvertisementTest : public ::testing::Test {
  protected:
    void SetUp() override {
        ASSERT_GE(sd_event_new(m_loop.reset_and_get_address()), 0);

        int fds[2];
        ASSERT_EQ(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds), 0);

        // The vtable must outlive the object, so it is static.
        static const sd_bus_vtable MANAGER[] = {
            SD_BUS_VTABLE_START(0),
            SD_BUS_METHOD("RegisterAdvertisement", "oa{sv}", "",
                          method_handler<&AdvertisementTest::on_register>, 0),
            SD_BUS_VTABLE_END,
        };

        sd_id128_t id{};
        ASSERT_GE(sd_id128_randomize(&id), 0);
        ASSERT_GE(sd_bus_new(m_bluez.reset_and_get_address()), 0);
        ASSERT_GE(sd_bus_set_fd(m_bluez.get(), fds[0], fds[0]), 0);
        ASSERT_GE(sd_bus_set_server(m_bluez.get(), 1, id), 0);
        // Every adapter path gets the manager, so a test decides through m_objects which one is
        // listed with it. sd-bus reserves the ObjectManager interface for itself, so the list
        // comes from a plain handler at "/".
        ASSERT_GE(sd_bus_add_fallback_vtable(m_bluez.get(), nullptr, "/org/bluez",
                                             ADVERTISING_MANAGER.data(), MANAGER, nullptr, this),
                  0);
        ASSERT_GE(sd_bus_add_object(m_bluez.get(), nullptr, "/",
                                    method_handler<&AdvertisementTest::on_list_objects>, this),
                  0);
        ASSERT_GE(sd_bus_start(m_bluez.get()), 0);
        ASSERT_GE(sd_bus_attach_event(m_bluez.get(), m_loop.get(), 0), 0);

        ASSERT_GE(sd_bus_new(m_hopd.reset_and_get_address()), 0);
        ASSERT_GE(sd_bus_set_fd(m_hopd.get(), fds[1], fds[1]), 0);
        ASSERT_GE(sd_bus_start(m_hopd.get()), 0);
        ASSERT_GE(sd_bus_attach_event(m_hopd.get(), m_loop.get(), 0), 0);
    }

    /** Advertise the test name, count the stops, and wait until BlueZ answers or it stops. */
    void advertise() {
        int error       = 0;
        m_advertisement = Advertisement::create(
            m_hopd.get(), std::string(LOCAL_NAME), [this] { ++m_stops; }, error);
        ASSERT_NE(m_advertisement, nullptr) << error;
        ASSERT_TRUE(run_until([this] { return m_answered || m_stops > 0; }));
    }

    /** Run the loop until done() holds, and give up after about ten seconds. */
    bool run_until(const std::function<bool()>& done) {
        for (int round = 0; round < 100 && !done(); ++round) {
            if (sd_event_run(m_loop.get(), 100'000) < 0) {
                return false;
            }
        }

        return done();
    }

    /**
     * Call a method of the advertisement as BlueZ does and wait for the reply. The reply stays
     * valid until the next call.
     */
    sd_bus_message* call_advertisement(const char* interface, const char* method) {
        BusSlot slot;
        m_reply.reset();

        EXPECT_GE(sd_bus_call_method_async(m_bluez.get(), slot.reset_and_get_address(), nullptr,
                                           OBJECT_PATH.data(), interface, method,
                                           bus_handler<&AdvertisementTest::on_reply>, this, ""),
                  0);
        EXPECT_TRUE(run_until([this] { return static_cast<bool>(m_reply); }));
        return m_reply.get();
    }

    // Order matters: the loop outlives both buses, and the advertisement goes first.
    EventLoop m_loop;
    TestBus m_bluez;
    TestBus m_hopd;
    std::unique_ptr<Advertisement> m_advertisement;

    // Fake BlueZ, with one adapter by default, as on the Pi.
    std::vector<FakeObject> m_objects = {
        {"/org/bluez", {"org.bluez.AgentManager1"}},
        {"/org/bluez/hci0", {std::string(ADAPTER), std::string(ADVERTISING_MANAGER)}},
    };
    bool m_refuse_list = false;  ///< Reject GetManagedObjects.
    bool m_refuse      = false;  ///< Reject RegisterAdvertisement.
    std::string m_adapter;       ///< The object that received RegisterAdvertisement.
    std::string m_registered;    ///< The advertisement path it received.
    std::string m_type;          ///< The Type property read during registration.
    std::string m_local_name;    ///< The LocalName property read during registration.
    bool m_discoverable = false; ///< The Discoverable property read during registration.
    bool m_answered     = false; ///< RegisterAdvertisement has a reply.
    int m_stops         = 0;     ///< How often the advertisement reported a stop.

  private:
    /** List m_objects with their interfaces, each with no properties. */
    void on_list_objects(sd_bus_message* call) {
        if (m_refuse_list) {
            sd_bus_reply_method_errorf(call, "org.freedesktop.DBus.Error.AccessDenied",
                                       "Not allowed");
            return;
        }

        BusMessage reply;
        ASSERT_GE(sd_bus_message_new_method_return(call, reply.reset_and_get_address()), 0);
        ASSERT_GE(sd_bus_message_open_container(reply.get(), 'a', "{oa{sa{sv}}}"), 0);
        for (const FakeObject& object : m_objects) {
            ASSERT_GE(sd_bus_message_open_container(reply.get(), 'e', "oa{sa{sv}}"), 0);
            ASSERT_GE(sd_bus_message_append(reply.get(), "o", object.path.c_str()), 0);
            ASSERT_GE(sd_bus_message_open_container(reply.get(), 'a', "{sa{sv}}"), 0);
            for (const std::string& interface : object.interfaces) {
                ASSERT_GE(sd_bus_message_append(reply.get(), "{sa{sv}}", interface.c_str(), 0), 0);
            }

            ASSERT_GE(sd_bus_message_close_container(reply.get()), 0);
            ASSERT_GE(sd_bus_message_close_container(reply.get()), 0);
        }

        ASSERT_GE(sd_bus_message_close_container(reply.get()), 0);
        ASSERT_GE(sd_bus_send(nullptr, reply.get(), nullptr), 0);
    }

    /** Like BlueZ, read the properties first and reply only after that. */
    void on_register(sd_bus_message* call) {
        m_adapter = sd_bus_message_get_path(call);

        const char* path = nullptr;
        ASSERT_GE(sd_bus_message_read(call, "o", &path), 0);
        m_registered = path;

        *m_registration.reset_and_get_address() = sd_bus_message_ref(call);
        ASSERT_GE(sd_bus_call_method_async(m_bluez.get(), m_properties_call.reset_and_get_address(),
                                           nullptr, path, "org.freedesktop.DBus.Properties",
                                           "GetAll", bus_handler<&AdvertisementTest::on_properties>,
                                           this, "s", INTERFACE.data()),
                  0);
    }

    /** Keep the properties BlueZ would broadcast, then answer the registration. */
    void on_properties(sd_bus_message* reply) {
        m_answered = true;
        ASSERT_EQ(sd_bus_message_get_error(reply), nullptr);
        ASSERT_GE(sd_bus_message_enter_container(reply, 'a', "{sv}"), 0);

        while (sd_bus_message_enter_container(reply, 'e', "sv") > 0) {
            const char* name = nullptr;
            ASSERT_GE(sd_bus_message_read(reply, "s", &name), 0);

            const std::string_view property(name);
            const char* text = nullptr;
            int flag         = 0;
            if (property == "Type") {
                ASSERT_GE(sd_bus_message_read(reply, "v", "s", &text), 0);
                m_type = text;
            } else if (property == "LocalName") {
                ASSERT_GE(sd_bus_message_read(reply, "v", "s", &text), 0);
                m_local_name = text;
            } else if (property == "Discoverable") {
                ASSERT_GE(sd_bus_message_read(reply, "v", "b", &flag), 0);
                m_discoverable = flag != 0;
            } else {
                ASSERT_GE(sd_bus_message_skip(reply, "v"), 0);
            }

            ASSERT_GE(sd_bus_message_exit_container(reply), 0);
        }

        if (m_refuse) {
            sd_bus_reply_method_errorf(m_registration.get(), "org.bluez.Error.Failed",
                                       "Maximum advertisements reached");
            return;
        }

        sd_bus_reply_method_return(m_registration.get(), "");
    }

    void on_reply(sd_bus_message* reply) {
        *m_reply.reset_and_get_address() = sd_bus_message_ref(reply);
    }

    BusMessage m_registration;
    BusSlot m_properties_call;
    BusMessage m_reply;
};

/** Register the advertisement on the Pi's adapter, so BlueZ starts broadcasting it. */
TEST_F(AdvertisementTest, RegistersWithTheAdapter) {
    advertise();
    EXPECT_EQ(m_adapter, "/org/bluez/hci0");
    EXPECT_EQ(m_registered, OBJECT_PATH);

    // BlueZ answered before this call, and the bus keeps the order, so the answer has arrived.
    call_advertisement("org.freedesktop.DBus.Peer", "Ping");
    EXPECT_EQ(m_stops, 0);
}

/** BlueZ broadcasts the name it reads, so configurators see HOP-<id>. */
TEST_F(AdvertisementTest, GivesBlueZItsName) {
    advertise();
    EXPECT_EQ(m_local_name, LOCAL_NAME);
}

/** A configurator must be able to see the device and connect to it. */
TEST_F(AdvertisementTest, AdvertisesAConnectableVisibleDevice) {
    advertise();
    EXPECT_EQ(m_type, "peripheral");
    EXPECT_TRUE(m_discoverable);
}

/** Skip an adapter without LE advertising, such as an old USB dongle. */
TEST_F(AdvertisementTest, PicksTheAdapterThatCanAdvertise) {
    m_objects = {
        {"/org/bluez/hci0", {std::string(ADAPTER)}},
        {"/org/bluez/hci0/dev_B8_27_EB_D6_41_8F", {"org.bluez.Device1"}},
        {"/org/bluez/hci1", {std::string(ADAPTER), std::string(ADVERTISING_MANAGER)}},
    };
    advertise();
    EXPECT_EQ(m_adapter, "/org/bluez/hci1");
}

/** Without an adapter that can advertise, nobody can find the device. */
TEST_F(AdvertisementTest, ReportsThatNoAdapterCanAdvertise) {
    m_objects = {{"/org/bluez", {"org.bluez.AgentManager1"}}};
    advertise();
    EXPECT_EQ(m_stops, 1);
    EXPECT_TRUE(m_adapter.empty());
}

/** A failed adapter list stops advertising like a missing adapter. */
TEST_F(AdvertisementTest, ReportsAFailedAdapterList) {
    m_refuse_list = true;
    advertise();
    EXPECT_EQ(m_stops, 1);
    EXPECT_TRUE(m_adapter.empty());
}

/** Without an advertisement nobody can find the device, so a rejection is a stop. */
TEST_F(AdvertisementTest, ReportsARejection) {
    m_refuse = true;
    advertise();
    EXPECT_TRUE(run_until([this] { return m_stops == 1; }));
}

/** BlueZ may drop the advertisement later, for example when the adapter goes down. */
TEST_F(AdvertisementTest, AnswersAndReportsARelease) {
    advertise();
    EXPECT_EQ(sd_bus_message_get_error(call_advertisement(INTERFACE.data(), "Release")), nullptr);
    EXPECT_EQ(m_stops, 1);
}

} // namespace
