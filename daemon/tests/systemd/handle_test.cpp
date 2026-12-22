#include "systemd/handle.hpp"
#include <gtest/gtest.h>

namespace {

using hop::daemon::systemd::EventLoop;
using hop::daemon::systemd::EventSource;
using hop::daemon::systemd::Handle;

// What the fake release function has seen.
int release_count    = 0;
int* released_object = nullptr;

/** Stands in for an unref function and records the call. */
void release(int* object) {
    ++release_count;
    released_object = object;
}

using FakeHandle = Handle<int*, release>;

class HandleTest : public ::testing::Test {
  protected:
    void SetUp() override {
        release_count   = 0;
        released_object = nullptr;
    }

    int first  = 1;
    int second = 2;
};

TEST_F(HandleTest, StartsEmpty) {
    {
        const FakeHandle handle;
        EXPECT_FALSE(handle);
        EXPECT_EQ(handle.get(), nullptr);
    }

    EXPECT_EQ(release_count, 0);
}

TEST_F(HandleTest, ReleasesOnDestruction) {
    {
        FakeHandle handle;
        *handle.reset_and_get_address() = &first;
        EXPECT_TRUE(handle);
        EXPECT_EQ(handle.get(), &first);
    }

    EXPECT_EQ(release_count, 1);
    EXPECT_EQ(released_object, &first);
}

TEST_F(HandleTest, PutReleasesThePreviousObject) {
    FakeHandle handle;
    *handle.reset_and_get_address() = &first;
    *handle.reset_and_get_address() = &second;

    EXPECT_EQ(release_count, 1);
    EXPECT_EQ(released_object, &first);
    EXPECT_EQ(handle.get(), &second);
}

TEST_F(HandleTest, ReleasesOnlyOnce) {
    {
        FakeHandle handle;
        *handle.reset_and_get_address() = &first;
        handle.reset();
        EXPECT_FALSE(handle);
    }

    EXPECT_EQ(release_count, 1);
}

/** Counts how often the loop ran the callback. */
int count_call(sd_event_source* /*source*/, void* userdata) {
    ++*static_cast<int*>(userdata);
    return 0;
}

TEST(EventSource, RunsWhileHeld) {
    EventLoop loop;
    ASSERT_GE(sd_event_new(loop.reset_and_get_address()), 0);

    int calls = 0;
    EventSource source;
    ASSERT_GE(sd_event_add_defer(loop.get(), source.reset_and_get_address(), count_call, &calls),
              0);

    EXPECT_GE(sd_event_run(loop.get(), 0), 0);
    EXPECT_EQ(calls, 1);
}

/** A callback in progress may hold its own reference; the source must not run again. */
TEST(EventSource, NeverRunsAfterReset) {
    EventLoop loop;
    ASSERT_GE(sd_event_new(loop.reset_and_get_address()), 0);

    int calls = 0;
    EventSource source;
    ASSERT_GE(sd_event_add_defer(loop.get(), source.reset_and_get_address(), count_call, &calls),
              0);

    sd_event_source* other_reference = sd_event_source_ref(source.get());
    source.reset();

    EXPECT_GE(sd_event_run(loop.get(), 0), 0);
    EXPECT_EQ(calls, 0);
    sd_event_source_unref(other_reference);
}

} // namespace
