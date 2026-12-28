#include "hop/systemd/managed_objects.hpp"
#include "hop/systemd/handle.hpp"
#include "test_bus.hpp"
#include <cerrno>
#include <gtest/gtest.h>
#include <string>
#include <vector>

namespace {

using hop::systemd::BusMessage;
using hop::systemd::read_managed_objects;
using hop::systemd::read_properties;
using hop::systemd::test::seal;
using hop::systemd::test::TestBus;

class ManagedObjectsTest : public ::testing::Test {
  protected:
    void SetUp() override {
        bus.new_message(message);
    }

    /** Append an object with one interface per name, each with one property. */
    void append_object(const char* path, const std::vector<const char*>& interfaces) {
        sd_bus_message* m = message.get();
        ASSERT_GE(sd_bus_message_open_container(m, 'e', "oa{sa{sv}}"), 0);
        ASSERT_GE(sd_bus_message_append(m, "o", path), 0);
        ASSERT_GE(sd_bus_message_open_container(m, 'a', "{sa{sv}}"), 0);
        for (const char* interface : interfaces) {
            ASSERT_GE(sd_bus_message_append(m, "{sa{sv}}", interface, 1, "Powered", "b", 1), 0);
        }

        ASSERT_GE(sd_bus_message_close_container(m), 0);
        ASSERT_GE(sd_bus_message_close_container(m), 0);
    }

    /** Record each interface as "path interface" and skip its properties. */
    int read_objects(std::vector<std::string>& seen) {
        return read_managed_objects(
            message.get(),
            [&seen](std::string_view path, std::string_view interface, sd_bus_message* properties) {
                seen.push_back(std::string(path) + ' ' + std::string(interface));
                return sd_bus_message_skip(properties, "a{sv}");
            });
    }

    TestBus bus;
    BusMessage message;
};

TEST_F(ManagedObjectsTest, VisitsEveryInterfaceOfEveryObject) {
    ASSERT_GE(sd_bus_message_open_container(message.get(), 'a', "{oa{sa{sv}}}"), 0);
    append_object("/org/bluez/hci0", {"org.bluez.Adapter1", "org.bluez.LEAdvertisingManager1"});
    append_object("/org/bluez/hci0/dev_1", {"org.bluez.Device1"});
    ASSERT_GE(sd_bus_message_close_container(message.get()), 0);
    seal(message.get());

    std::vector<std::string> seen;
    EXPECT_EQ(read_objects(seen), 0);
    EXPECT_EQ(seen, (std::vector<std::string>{"/org/bluez/hci0 org.bluez.Adapter1",
                                              "/org/bluez/hci0 org.bluez.LEAdvertisingManager1",
                                              "/org/bluez/hci0/dev_1 org.bluez.Device1"}));
}

TEST_F(ManagedObjectsTest, ReadsAnEmptyList) {
    ASSERT_GE(sd_bus_message_append(message.get(), "a{oa{sa{sv}}}", 0), 0);
    seal(message.get());

    std::vector<std::string> seen;
    EXPECT_EQ(read_objects(seen), 0);
    EXPECT_TRUE(seen.empty());
}

TEST_F(ManagedObjectsTest, StopsAtTheFirstVisitorError) {
    ASSERT_GE(sd_bus_message_open_container(message.get(), 'a', "{oa{sa{sv}}}"), 0);
    append_object("/a", {"org.example.First", "org.example.Second"});
    ASSERT_GE(sd_bus_message_close_container(message.get()), 0);
    seal(message.get());

    int visits = 0;
    EXPECT_EQ(read_managed_objects(message.get(),
                                   [&visits](std::string_view, std::string_view, sd_bus_message*) {
                                       ++visits;
                                       return -ECANCELED;
                                   }),
              -ECANCELED);
    EXPECT_EQ(visits, 1);
}

TEST_F(ManagedObjectsTest, RejectsAnotherType) {
    ASSERT_GE(sd_bus_message_append(message.get(), "as", 1, "/org/bluez"), 0);
    seal(message.get());

    std::vector<std::string> seen;
    EXPECT_LT(read_objects(seen), 0);
}

TEST_F(ManagedObjectsTest, ReadsPropertiesInOrder) {
    ASSERT_GE(sd_bus_message_append(message.get(), "a{sv}", 3, "Name", "s", "HOP-3F9A12C4", "RSSI",
                                    "n", -60, "Paired", "b", 0),
              0);
    seal(message.get());

    std::vector<std::string> names;
    std::string name;
    EXPECT_EQ(read_properties(message.get(),
                              [&](std::string_view property, sd_bus_message* value) {
                                  names.emplace_back(property);
                                  if (property != "Name") {
                                      return sd_bus_message_skip(value, "v");
                                  }

                                  const char* text = nullptr;
                                  const int result = sd_bus_message_read(value, "v", "s", &text);
                                  if (result >= 0) {
                                      name = text;
                                  }

                                  return result;
                              }),
              0);
    EXPECT_EQ(names, (std::vector<std::string>{"Name", "RSSI", "Paired"}));
    EXPECT_EQ(name, "HOP-3F9A12C4");
}

TEST_F(ManagedObjectsTest, StopsAtAPropertyThatWasNotRead) {
    ASSERT_GE(sd_bus_message_append(message.get(), "a{sv}", 1, "Name", "s", "HOP-3F9A12C4"), 0);
    seal(message.get());

    // The visitor leaves the value unread, so the entry cannot be closed.
    EXPECT_LT(read_properties(message.get(), [](std::string_view, sd_bus_message*) { return 0; }),
              0);
}

/** An array of strings cannot be interpreted as a property dictionary. */
TEST_F(ManagedObjectsTest, RejectsTheWrongPropertyTypeBeforeVisiting) {
    ASSERT_GE(sd_bus_message_append(message.get(), "as", 1, "Powered"), 0);
    seal(message.get());
    EXPECT_LT(read_properties(message.get(),
                              [](std::string_view, sd_bus_message*) {
                                  ADD_FAILURE() << "Unexpected property";
                                  return 0;
                              }),
              0);
}

} // namespace
