#include "storage/file_store.hpp"
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <limits>
#include <stdlib.h>
#include <sys/stat.h>

namespace {

using namespace hop::daemon;
using hop::provisioning::ResultCode;

/** Give each test a private directory on the local filesystem. */
class FileProvisioningStoreTest : public testing::Test {
  protected:
    void SetUp() override {
        ASSERT_NE(mkdtemp(directory), nullptr);
        path = std::filesystem::path(directory) / "state";
    }

    void TearDown() override {
        std::error_code error;
        if (!path.empty()) {
            std::filesystem::remove_all(directory, error);
            EXPECT_FALSE(error);
        }
    }

    char directory[32] = "/tmp/hop-store-XXXXXX";
    std::filesystem::path path;
};

/** Only a missing state file in an accessible directory means first use. */
TEST_F(FileProvisioningStoreTest, DistinguishesFirstUseFromStorageFailure) {
    FileProvisioningStore store(path);
    EXPECT_EQ(store.load(), ProvisioningState{IdleState{}});

    FileProvisioningStore unavailable(path / "missing");
    EXPECT_FALSE(unavailable.load());
    EXPECT_FALSE(unavailable.save(ConfiguredState{42}));
}

/** Every state survives a reopen unchanged. */
TEST_F(FileProvisioningStoreTest, ReopensEachState) {
    const auto id = std::numeric_limits<std::uint64_t>::max();
    const ProvisioningState states[] = {
        StartingState{{id, hop::ConnectionUuid{1, 2, 3}}},
        FailedState{id, ResultCode::AuthenticationFailed},
        ConfiguredState{id},
        CompletedState{id},
        IdleState{},
    };
    FileProvisioningStore writer(path);
    for (const auto& state : states) {
        ASSERT_TRUE(writer.save(state));
        EXPECT_EQ(FileProvisioningStore(path).load(), state);
    }
}

/** Readers holding the old file must see an intact state after replacement. */
TEST_F(FileProvisioningStoreTest, ReplacesPrivateFileAtomically) {
    FileProvisioningStore store(path);
    ASSERT_TRUE(store.save(FailedState{41, ResultCode::AuthenticationFailed}));
    std::ifstream previous(path);
    ASSERT_TRUE(store.save(ConfiguredState{42}));
    std::string line;
    ASSERT_TRUE(std::getline(previous, line));
    EXPECT_EQ(line, "HOP1 failed 41 2");
    struct stat status {};
    ASSERT_EQ(stat(path.c_str(), &status), 0);
    EXPECT_EQ(status.st_mode & 0777, 0600);
}

/** A state that cannot be encoded must leave the last valid one intact. */
TEST_F(FileProvisioningStoreTest, PreservesStateWhenEncodingFails) {
    FileProvisioningStore store(path);
    ASSERT_TRUE(store.save(FailedState{42, ResultCode::AuthenticationFailed}));
    EXPECT_FALSE(store.save(StartingState{{43, hop::ConnectionUuid{}}}));
    EXPECT_EQ(store.load(), ProvisioningState{(FailedState{42, ResultCode::AuthenticationFailed})});
}

/** A corrupt file must never reopen provisioning as Idle. */
TEST_F(FileProvisioningStoreTest, RejectsCorruptFile) {
    std::ofstream(path) << "HOP1 failed 42\n";
    EXPECT_FALSE(FileProvisioningStore(path).load());
}

} // namespace
