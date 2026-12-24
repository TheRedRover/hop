#include "hop/configurator/inventory.hpp"
#include <gtest/gtest.h>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using hop::configurator::check_entries;
using hop::configurator::EntryIssues;
using hop::configurator::InventoryEntry;
using hop::configurator::make_entry;
using hop::configurator::parse_device_id;
using hop::configurator::parse_key;

// Synthetic keys, never staged on a real device.
constexpr std::string_view KEY_A =
    "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
constexpr std::string_view KEY_B =
    "f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff000102030405060708090a0b0c0d0e0f";

TEST(Inventory, ReadsAnIdInEitherCaseWithSpaces) {
    EXPECT_EQ(parse_device_id(" 3f9a12C4\t"), "3F9A12C4");
}

TEST(Inventory, RejectsAnInvalidId) {
    EXPECT_FALSE(parse_device_id("").has_value());
    EXPECT_FALSE(parse_device_id("3F9A12").has_value());
    EXPECT_FALSE(parse_device_id("3F9A12C4G").has_value());
    EXPECT_FALSE(parse_device_id("3F9A 12C4").has_value());
}

TEST(Inventory, ReadsAKeyWithSpaces) {
    const auto key = parse_key(std::string(" ") + std::string(KEY_A) + " ");

    ASSERT_TRUE(key.has_value());
    EXPECT_EQ(key->bytes()[31], 0x1F);
}

TEST(Inventory, RejectsAnInvalidKey) {
    EXPECT_FALSE(parse_key("").has_value());
    EXPECT_FALSE(parse_key(KEY_A.substr(1)).has_value());
}

TEST(Inventory, KeepsNoKeyFromSwappedFields) {
    const InventoryEntry entry = make_entry(KEY_A, "3F9A12C4");

    EXPECT_FALSE(entry.device_id.has_value());
    EXPECT_FALSE(entry.psk.has_value());
}

TEST(Inventory, FindsNoIssueInAValidEntry) {
    const std::vector<InventoryEntry> entries{make_entry("3F9A12C4", KEY_A)};

    const std::vector<EntryIssues> issues = check_entries(entries);

    ASSERT_EQ(issues.size(), 1U);
    EXPECT_TRUE(issues[0].is_ready());
}

TEST(Inventory, FlagsAnInvalidIdAndKey) {
    const std::vector<InventoryEntry> entries{make_entry("3F9A12", "not a key")};

    const std::vector<EntryIssues> issues = check_entries(entries);

    ASSERT_EQ(issues.size(), 1U);
    EXPECT_TRUE(issues[0].invalid_id);
    EXPECT_TRUE(issues[0].invalid_key);
    EXPECT_FALSE(issues[0].is_ready());
}

TEST(Inventory, FlagsBothEntriesOfADuplicateId) {
    const std::vector<InventoryEntry> entries{make_entry("3F9A12C4", KEY_A),
                                              make_entry("7B21E0D9", KEY_B),
                                              make_entry("3f9a12c4", KEY_B)};

    const std::vector<EntryIssues> issues = check_entries(entries);

    EXPECT_TRUE(issues[0].duplicate_id);
    EXPECT_FALSE(issues[1].duplicate_id);
    EXPECT_TRUE(issues[2].duplicate_id);
}

TEST(Inventory, FlagsBothEntriesOfARepeatedKey) {
    const std::vector<InventoryEntry> entries{make_entry("3F9A12C4", KEY_A),
                                              make_entry("7B21E0D9", KEY_B),
                                              make_entry("C0FFEE00", KEY_A)};

    const std::vector<EntryIssues> issues = check_entries(entries);

    EXPECT_TRUE(issues[0].repeated_key);
    EXPECT_FALSE(issues[1].repeated_key);
    EXPECT_TRUE(issues[2].repeated_key);
}

TEST(Inventory, DoesNotPairEntriesThatLackAnIdOrAKey) {
    const std::vector<InventoryEntry> entries{make_entry("bad", ""), make_entry("bad", "")};

    const std::vector<EntryIssues> issues = check_entries(entries);

    EXPECT_FALSE(issues[0].duplicate_id);
    EXPECT_FALSE(issues[0].repeated_key);
}

} // namespace
