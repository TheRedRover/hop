#include "device_table.hpp"
#include <cerrno>
#include <gtest/gtest.h>
#include <string>
#include <string_view>
#include <vector>

namespace {

using hop::configurator::AttemptStage;
using hop::configurator::AttemptState;
using hop::configurator::DeviceRow;
using hop::configurator::DeviceTable;
using hop::configurator::Failed;
using hop::configurator::Free;
using hop::configurator::InProgress;
using hop::configurator::KeySource;
using hop::configurator::make_entry;
using hop::configurator::RowAction;
using hop::configurator::Succeeded;
using hop::configurator::Unreachable;
using hop::provisioning::ResultCode;

// Synthetic keys, never staged on a real device.
constexpr std::string_view KEY_A =
    "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
constexpr std::string_view KEY_B =
    "f0f1f2f3f4f5f6f7f8f9fafbfcfdfeff000102030405060708090a0b0c0d0e0f";

/** Return the IDs of the rows in display order, with "-" for a row without one. */
std::vector<std::string> ids_of(const std::vector<DeviceRow>& rows) {
    std::vector<std::string> ids;
    for (const DeviceRow& row : rows) {
        ids.push_back(row.device_id.value_or("-"));
    }

    return ids;
}

/** A table whose inventory lists one device that the scanner has found. */
class StartableDeviceTest : public ::testing::Test {
  protected:
    void SetUp() override {
        table.load_inventory({make_entry("3F9A12C4", KEY_A)});
        table.set_nearby({"3F9A12C4"});
    }

    /** Return the only row. */
    DeviceRow row() const {
        const std::vector<DeviceRow> rows = table.rows();
        EXPECT_EQ(rows.size(), 1U);
        return rows.at(0);
    }

    DeviceTable table;
};

TEST(DeviceTable, ShowsTheInventoryThenAddedRowsThenUnlistedFoundDevices) {
    DeviceTable table;
    table.set_nearby({"00000002"});
    table.load_inventory({make_entry("3F9A12C4", KEY_A), make_entry("bad", KEY_B)});
    table.set_nearby({"00000002", "3F9A12C4"});
    EXPECT_EQ(table.add_row(), 2U);

    const std::vector<DeviceRow> rows = table.rows();
    EXPECT_EQ(ids_of(rows), (std::vector<std::string>{"3F9A12C4", "-", "-", "00000002"}));
    EXPECT_TRUE(rows[0].nearby);
    EXPECT_FALSE(rows[1].nearby);
    EXPECT_TRUE(rows[1].issues.invalid_id);
    EXPECT_FALSE(rows[1].added_by_hand);
    EXPECT_TRUE(rows[2].added_by_hand);
    EXPECT_FALSE(rows[0].only_found);
    EXPECT_FALSE(rows[2].only_found);
    EXPECT_TRUE(rows[3].only_found);
}

TEST(DeviceTable, WaitsForAListedDeviceToBeFound) {
    DeviceTable table;
    table.load_inventory({make_entry("3F9A12C4", KEY_A)});

    const DeviceRow row = table.rows().at(0);
    EXPECT_FALSE(row.nearby);
    EXPECT_EQ(row.key, KeySource::File);
    EXPECT_EQ(row.action, RowAction::None);
    EXPECT_FALSE(table.credentials("3F9A12C4").has_value());
}

TEST_F(StartableDeviceTest, OffersToStartAFoundDeviceWithAKey) {
    EXPECT_EQ(row().action, RowAction::Start);

    const auto credentials = table.credentials("3F9A12C4");
    ASSERT_TRUE(credentials.has_value());
    EXPECT_EQ(credentials->device_id, "3F9A12C4");
    EXPECT_EQ(credentials->psk.bytes()[31], 0x1F);
}

TEST(DeviceTable, NeedsAKeyForAnUnlistedDevice) {
    DeviceTable table;
    table.set_nearby({"3F9A12C4"});

    const DeviceRow row = table.rows().at(0);
    EXPECT_EQ(row.key, KeySource::None);
    EXPECT_TRUE(row.issues.invalid_key);
    EXPECT_EQ(row.action, RowAction::None);
}

TEST(DeviceTable, StartsAnUnlistedDeviceWithATypedKey) {
    DeviceTable table;
    table.set_nearby({"3F9A12C4"});

    EXPECT_TRUE(table.type_key(0, KEY_A));
    const DeviceRow row = table.rows().at(0);
    EXPECT_EQ(row.key, KeySource::Typed);
    EXPECT_EQ(row.action, RowAction::Start);
}

TEST_F(StartableDeviceTest, PrefersATypedKeyToTheFile) {
    EXPECT_TRUE(table.type_key(0, KEY_B));

    EXPECT_EQ(row().key, KeySource::Typed);
    EXPECT_EQ(table.credentials("3F9A12C4")->psk.bytes()[0], 0xF0);
}

TEST(DeviceTable, RejectsAnInvalidOrMisplacedTypedKey) {
    DeviceTable table;
    table.load_inventory({make_entry("bad", KEY_B)});
    table.set_nearby({"3F9A12C4"});

    EXPECT_FALSE(table.type_key(1, "abc"));
    EXPECT_FALSE(table.type_key(0, KEY_A));
    EXPECT_FALSE(table.type_key(2, KEY_A));
    EXPECT_EQ(table.rows().at(1).key, KeySource::None);
}

TEST(DeviceTable, FillsInARowAddedByHand) {
    DeviceTable table;
    const std::size_t row = table.add_row();
    EXPECT_TRUE(table.rows().at(row).issues.invalid_id);

    EXPECT_TRUE(table.type_device_id(row, " 3f9a12c4"));
    EXPECT_TRUE(table.type_key(row, KEY_A));
    DeviceRow added = table.rows().at(row);
    EXPECT_EQ(added.device_id, "3F9A12C4");
    EXPECT_EQ(added.key, KeySource::Typed);
    EXPECT_FALSE(added.nearby);
    EXPECT_EQ(added.action, RowAction::None);

    // The scanner finds it later, and the added row takes it instead of a row of its own.
    table.set_nearby({"3F9A12C4"});
    ASSERT_EQ(table.rows().size(), 1U);
    EXPECT_EQ(table.rows().at(0).action, RowAction::Start);
}

TEST(DeviceTable, ClearsTheIdOfAnAddedRowWhenTheTypedOneIsInvalid) {
    DeviceTable table;
    const std::size_t row = table.add_row();
    EXPECT_TRUE(table.type_device_id(row, "3F9A12C4"));

    EXPECT_FALSE(table.type_device_id(row, "3F9A12"));
    EXPECT_FALSE(table.rows().at(row).device_id.has_value());
}

TEST(DeviceTable, TypesIdsOnlyIntoAddedRows) {
    DeviceTable table;
    table.load_inventory({make_entry("bad", KEY_B)});

    EXPECT_FALSE(table.type_device_id(0, "3F9A12C4"));
    EXPECT_FALSE(table.type_device_id(1, "3F9A12C4"));
}

TEST(DeviceTable, ShowsADuplicateOfAnAddedRow) {
    DeviceTable table;
    table.load_inventory({make_entry("3F9A12C4", KEY_A)});
    const std::size_t row = table.add_row();

    EXPECT_TRUE(table.type_device_id(row, "3F9A12C4"));
    const std::vector<DeviceRow> rows = table.rows();
    EXPECT_TRUE(rows[0].issues.duplicate_id);
    EXPECT_TRUE(rows[1].issues.duplicate_id);
}

TEST(DeviceTable, MovesAFoundDeviceToTheEndWithoutAKeyWhenItsRowGoes) {
    DeviceTable table;
    table.load_inventory({make_entry("3F9A12C4", KEY_A), make_entry("00000001", KEY_B)});
    table.set_nearby({"3F9A12C4"});
    EXPECT_TRUE(table.type_key(0, KEY_B));

    EXPECT_TRUE(table.remove_row(0));
    const std::vector<DeviceRow> rows = table.rows();
    EXPECT_EQ(ids_of(rows), (std::vector<std::string>{"00000001", "3F9A12C4"}));
    EXPECT_EQ(rows[1].key, KeySource::None);
    EXPECT_EQ(rows[1].action, RowAction::None);
    EXPECT_FALSE(rows[1].removable);
}

TEST(DeviceTable, RemovesARowAddedByHand) {
    DeviceTable table;
    table.set_nearby({"00000002"});
    const std::size_t row = table.add_row();

    EXPECT_TRUE(table.remove_row(row));
    EXPECT_EQ(ids_of(table.rows()), std::vector<std::string>{"00000002"});
}

TEST(DeviceTable, ClearsTheKeyAndOutcomeOfAFoundDevice) {
    DeviceTable table;
    table.set_nearby({"00000002"});
    EXPECT_FALSE(table.rows().at(0).removable);
    EXPECT_FALSE(table.remove_row(0));

    EXPECT_TRUE(table.type_key(0, KEY_A));
    table.attempt_queued("00000002", 7);
    table.attempt_finished(7, Unreachable{-EHOSTDOWN});
    EXPECT_TRUE(table.remove_row(0));

    const DeviceRow row = table.rows().at(0);
    EXPECT_EQ(row.key, KeySource::None);
    EXPECT_EQ(row.state, AttemptState::NotStarted);
    EXPECT_FALSE(row.outcome.has_value());
}

TEST_F(StartableDeviceTest, KeepsARowWhileItsAttemptRuns) {
    EXPECT_TRUE(row().removable);
    table.attempt_queued("3F9A12C4", 7);
    EXPECT_FALSE(row().removable);
    EXPECT_FALSE(table.remove_row(0));

    table.attempt_stage(7, AttemptStage::Connecting);
    EXPECT_FALSE(table.remove_row(0));

    table.attempt_finished(7, Unreachable{-EHOSTDOWN});
    EXPECT_TRUE(row().removable);
    EXPECT_TRUE(table.remove_row(0));
}

TEST(DeviceTable, KeepsTheOrderInWhichDevicesWereFirstHeard) {
    DeviceTable table;
    table.set_nearby({"00000002"});
    table.set_nearby({"00000001", "00000002"});

    EXPECT_EQ(ids_of(table.rows()), (std::vector<std::string>{"00000002", "00000001"}));
}

TEST_F(StartableDeviceTest, KeepsAListedDeviceThatGoesWithoutAStartButton) {
    table.set_nearby({});

    EXPECT_FALSE(row().nearby);
    EXPECT_EQ(row().action, RowAction::None);
    EXPECT_FALSE(table.credentials("3F9A12C4").has_value());

    table.set_nearby({"3F9A12C4"});
    EXPECT_EQ(row().action, RowAction::Start);
}

TEST(DeviceTable, KeepsAnUnlistedDeviceThatGoesWithoutAStartButton) {
    DeviceTable table;
    table.set_nearby({"00000002", "00000003"});
    EXPECT_TRUE(table.type_key(1, KEY_B));
    table.set_nearby({});

    const std::vector<DeviceRow> rows = table.rows();
    EXPECT_EQ(ids_of(rows), (std::vector<std::string>{"00000002", "00000003"}));
    EXPECT_FALSE(rows[0].nearby);
    EXPECT_FALSE(rows[1].nearby);
    EXPECT_EQ(rows[1].key, KeySource::Typed);
    EXPECT_EQ(rows[1].action, RowAction::None);

    table.set_nearby({"00000003"});
    EXPECT_EQ(table.rows().at(1).action, RowAction::Start);
}

TEST(DeviceTable, ForgetsAGoneDeviceWhenItsRowIsRemoved) {
    DeviceTable table;
    table.set_nearby({"00000002"});
    EXPECT_TRUE(table.type_key(0, KEY_A));
    table.set_nearby({});

    EXPECT_TRUE(table.remove_row(0));
    EXPECT_TRUE(table.rows().empty());

    table.set_nearby({"00000002"});
    const std::vector<DeviceRow> rows = table.rows();
    EXPECT_EQ(ids_of(rows), std::vector<std::string>{"00000002"});
    EXPECT_EQ(rows[0].key, KeySource::None);
}

TEST(DeviceTable, RemovesAGoneDeviceWithoutAKey) {
    DeviceTable table;
    table.set_nearby({"00000002"});
    table.set_nearby({});

    EXPECT_TRUE(table.rows().at(0).removable);
    EXPECT_TRUE(table.remove_row(0));
    EXPECT_TRUE(table.rows().empty());
}

TEST_F(StartableDeviceTest, ForgetsAGoneDeviceWhenItsListedRowIsRemoved) {
    table.attempt_queued("3F9A12C4", 7);
    table.attempt_finished(7, Succeeded{true});
    table.set_nearby({});

    EXPECT_TRUE(table.remove_row(0));
    EXPECT_TRUE(table.rows().empty());
}

TEST(DeviceTable, RefusesToRemoveAMissingRow) {
    DeviceTable table;

    EXPECT_FALSE(table.remove_row(0));
}

TEST(DeviceTable, FindsARepeatedKeyAcrossTheFileAndTypedKeys) {
    DeviceTable table;
    table.load_inventory({make_entry("3F9A12C4", KEY_A)});
    table.set_nearby({"3F9A12C4", "00000001"});

    EXPECT_TRUE(table.type_key(1, KEY_A));
    const std::vector<DeviceRow> rows = table.rows();
    EXPECT_TRUE(rows[0].issues.repeated_key);
    EXPECT_TRUE(rows[1].issues.repeated_key);
    EXPECT_EQ(rows[0].action, RowAction::None);
    EXPECT_EQ(rows[1].action, RowAction::None);
}

TEST_F(StartableDeviceTest, FollowsAnAttemptToItsSuccess) {
    table.attempt_queued("3F9A12C4", 7);
    EXPECT_EQ(row().state, AttemptState::Queued);
    EXPECT_EQ(row().action, RowAction::None);

    table.attempt_stage(7, AttemptStage::Configuring);
    EXPECT_EQ(row().state, AttemptState::Running);
    EXPECT_EQ(row().stage, AttemptStage::Configuring);

    table.attempt_finished(7, Succeeded{true});
    EXPECT_EQ(row().state, AttemptState::Finished);
    EXPECT_TRUE(std::holds_alternative<Succeeded>(*row().outcome));
    EXPECT_EQ(row().action, RowAction::None);
    EXPECT_FALSE(table.credentials("3F9A12C4").has_value());
}

TEST_F(StartableDeviceTest, OffersARetryAfterAnAttemptThatDidNotSucceed) {
    table.attempt_queued("3F9A12C4", 7);
    table.attempt_finished(7, Unreachable{-EHOSTDOWN});
    EXPECT_EQ(row().action, RowAction::Retry);

    table.attempt_queued("3F9A12C4", 8);
    table.attempt_finished(8, Failed{ResultCode::AuthenticationFailed});
    EXPECT_EQ(row().action, RowAction::Retry);
    EXPECT_TRUE(table.credentials("3F9A12C4").has_value());
}

TEST_F(StartableDeviceTest, IgnoresAnUnknownAttempt) {
    table.attempt_queued("3F9A12C4", 7);
    table.attempt_finished(3, Succeeded{true});

    EXPECT_EQ(row().state, AttemptState::Queued);
}

TEST_F(StartableDeviceTest, KeepsTheAttemptWhenAnotherInventoryLoads) {
    table.attempt_queued("3F9A12C4", 7);
    table.load_inventory({make_entry("3F9A12C4", KEY_B)});

    EXPECT_EQ(row().state, AttemptState::Queued);
}

TEST_F(StartableDeviceTest, ChecksADeviceInRangeWithAKey) {
    EXPECT_TRUE(row().checkable);

    table.set_nearby({});
    EXPECT_FALSE(row().checkable);

    table.set_nearby({"3F9A12C4"});
    table.load_inventory({make_entry("3F9A12C4", "")});
    EXPECT_FALSE(row().checkable);
}

TEST_F(StartableDeviceTest, FollowsACheck) {
    table.check_queued("3F9A12C4", 7);
    EXPECT_EQ(row().state, AttemptState::Queued);
    EXPECT_TRUE(row().checking);
    EXPECT_FALSE(row().checkable);
    EXPECT_EQ(row().action, RowAction::None);

    table.attempt_stage(7, AttemptStage::Connecting);
    EXPECT_EQ(row().state, AttemptState::Running);

    table.attempt_finished(7, Free{});
    EXPECT_EQ(row().state, AttemptState::Finished);
    EXPECT_TRUE(row().checkable);
}

TEST_F(StartableDeviceTest, KeepsStartVisibleUntilTheScannerFindsTheCheckedDeviceAgain) {
    table.check_queued("3F9A12C4", 7);
    EXPECT_EQ(row().button_action(), RowAction::Start);
    EXPECT_EQ(row().action, RowAction::None);
    table.attempt_stage(7, AttemptStage::Connecting);
    EXPECT_EQ(row().button_action(), RowAction::Start);
    EXPECT_EQ(row().action, RowAction::None);

    table.set_nearby({});
    table.attempt_finished(7, Free{});
    EXPECT_EQ(row().button_action(), RowAction::Start);
    EXPECT_EQ(row().action, RowAction::None);
    EXPECT_FALSE(table.credentials("3F9A12C4").has_value());

    table.set_nearby({"3F9A12C4"});
    EXPECT_EQ(row().action, RowAction::Start);
}

TEST_F(StartableDeviceTest, KeepsRetryVisibleAfterFailureButHidesItAfterSuccess) {
    table.attempt_queued("3F9A12C4", 7);
    table.attempt_finished(7, Failed{ResultCode::NetworkNotFound});
    table.set_nearby({});
    EXPECT_EQ(row().button_action(), RowAction::Retry);
    EXPECT_EQ(row().action, RowAction::None);

    table.set_nearby({"3F9A12C4"});
    EXPECT_EQ(row().action, RowAction::Retry);
    table.attempt_queued("3F9A12C4", 8);
    table.attempt_finished(8, Succeeded{true});
    EXPECT_EQ(row().button_action(), RowAction::None);
}

TEST_F(StartableDeviceTest, OffersAStartAfterACheckFindsTheDeviceFreeOrBusy) {
    table.check_queued("3F9A12C4", 7);
    table.attempt_finished(7, Free{});
    EXPECT_EQ(row().action, RowAction::Start);

    table.check_queued("3F9A12C4", 8);
    table.attempt_finished(8, InProgress{});
    EXPECT_EQ(row().action, RowAction::Start);
}

TEST_F(StartableDeviceTest, OffersARetryAfterACheckFindsAFailure) {
    table.check_queued("3F9A12C4", 7);
    table.attempt_finished(7, Failed{ResultCode::NetworkNotFound});

    EXPECT_EQ(row().action, RowAction::Retry);
}

TEST_F(StartableDeviceTest, ChecksADeviceWhoseSuccessWasNotAcknowledged) {
    table.attempt_queued("3F9A12C4", 7);
    table.attempt_finished(7, Succeeded{false});
    EXPECT_EQ(row().action, RowAction::None);
    EXPECT_TRUE(row().checkable);
    EXPECT_TRUE(table.credentials("3F9A12C4").has_value());

    table.check_queued("3F9A12C4", 8);
    table.attempt_finished(8, Succeeded{true});
    EXPECT_FALSE(row().checkable);
    EXPECT_FALSE(table.credentials("3F9A12C4").has_value());
}

TEST_F(StartableDeviceTest, MarksAnAttemptAfterACheckAsNoCheck) {
    table.check_queued("3F9A12C4", 7);
    table.attempt_finished(7, Free{});
    table.attempt_queued("3F9A12C4", 8);

    EXPECT_FALSE(row().checking);
}

} // namespace
