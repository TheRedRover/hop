#include "inventory_csv.hpp"
#include <gtest/gtest.h>
#include <initializer_list>
#include <string>
#include <string_view>

namespace {

using hop::configurator::read_inventory_csv;

// A synthetic key, never staged on a real device.
constexpr std::string_view KEY = "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";

/** Join the lines of a file with newlines. */
std::string file_of(std::initializer_list<std::string_view> lines) {
    std::string text;
    for (const std::string_view line : lines) {
        text.append(line);
        text.push_back('\n');
    }

    return text;
}

/** Build a CSV row from two fields. */
std::string row(std::string_view first, std::string_view second) {
    return std::string(first) + "," + std::string(second);
}

TEST(InventoryCsv, ReadsEveryRow) {
    const auto entries =
        read_inventory_csv(file_of({"device_id,psk", row("3F9A12C4", KEY), row("7b21e0d9", KEY)}));

    ASSERT_TRUE(entries.has_value());
    ASSERT_EQ(entries->size(), 2U);
    EXPECT_EQ((*entries)[0].device_id, "3F9A12C4");
    EXPECT_TRUE((*entries)[0].psk.has_value());
    EXPECT_EQ((*entries)[1].device_id, "7B21E0D9");
    EXPECT_TRUE((*entries)[1].psk.has_value());
}

TEST(InventoryCsv, RequiresTheHeader) {
    EXPECT_FALSE(read_inventory_csv(file_of({row("3F9A12C4", KEY)})).has_value());
    EXPECT_FALSE(read_inventory_csv(file_of({"ssid,password", "Office,secret"})).has_value());
    EXPECT_FALSE(read_inventory_csv("").has_value());
}

TEST(InventoryCsv, AcceptsWhatSpreadsheetsWrite) {
    const std::string text = "\xEF\xBB\xBF"
                             "device_id,psk\r\n"
                             " 3F9A12C4 , " +
                             std::string(KEY) + " \r\n\r\n";

    const auto entries = read_inventory_csv(text);

    ASSERT_TRUE(entries.has_value());
    ASSERT_EQ(entries->size(), 1U);
    EXPECT_EQ((*entries)[0].device_id, "3F9A12C4");
    EXPECT_TRUE((*entries)[0].psk.has_value());
}

TEST(InventoryCsv, KeepsAnInvalidRowToBeFixed) {
    const auto entries = read_inventory_csv(file_of({"device_id,psk", row("3F9A12", KEY)}));

    ASSERT_TRUE(entries.has_value());
    ASSERT_EQ(entries->size(), 1U);
    EXPECT_FALSE((*entries)[0].device_id.has_value());
    EXPECT_TRUE((*entries)[0].psk.has_value());
}

TEST(InventoryCsv, DropsTheKeyOfARowWithoutTwoFields) {
    const auto entries =
        read_inventory_csv(file_of({"device_id,psk", "3F9A12C4", row("7B21E0D9", KEY) + ",extra"}));

    ASSERT_TRUE(entries.has_value());
    ASSERT_EQ(entries->size(), 2U);
    EXPECT_EQ((*entries)[0].device_id, "3F9A12C4");
    EXPECT_FALSE((*entries)[0].psk.has_value());
    EXPECT_EQ((*entries)[1].device_id, "7B21E0D9");
    EXPECT_FALSE((*entries)[1].psk.has_value());
}

} // namespace
