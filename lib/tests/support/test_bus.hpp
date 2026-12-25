#ifndef HOP_LIB_TESTS_SUPPORT_TEST_BUS_HPP
#define HOP_LIB_TESTS_SUPPORT_TEST_BUS_HPP

#include "hop/systemd/handle.hpp"
#include <gtest/gtest.h>
#include <sys/socket.h>
#include <systemd/sd-bus.h>
#include <unistd.h>

namespace hop::systemd::test {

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
inline void seal(sd_bus_message* message) {
    EXPECT_GE(sd_bus_message_seal(message, 1, 0), 0);
    EXPECT_GE(sd_bus_message_rewind(message, 1), 0);
}

} // namespace hop::systemd::test

#endif // HOP_LIB_TESTS_SUPPORT_TEST_BUS_HPP
