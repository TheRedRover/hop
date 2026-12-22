#ifndef HOP_DAEMON_SRC_SYSTEMD_HANDLE_HPP
#define HOP_DAEMON_SRC_SYSTEMD_HANDLE_HPP

#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>
#include <type_traits>
#include <utility>

namespace hop::daemon::systemd {

/**
 * Owns one reference to a libsystemd object and releases it before reuse or destruction.
 * P is the pointer that libsystemd hands out, such as sd_bus_message*. Release is the matching
 * unref function, such as sd_bus_message_unref.
 */
template <class P, auto Release>
class Handle {
    static_assert(std::is_pointer_v<P>, "Handle holds a pointer, such as sd_event*");

  public:
    /** Create an empty handle. A C call fills it in through reset_and_get_address(). */
    Handle() = default;

    Handle(const Handle&)            = delete;
    Handle& operator=(const Handle&) = delete;

    /** Release the object if one is still held. */
    ~Handle() {
        reset();
    }

    /** Release the object now. For an event source or a bus slot this cancels its callback. */
    void reset() noexcept {
        if (m_object != nullptr) {
            Release(std::exchange(m_object, nullptr));
        }
    }

    /** Release any held object and return the address of the empty field for a C call to fill. */
    [[nodiscard]]
    P* reset_and_get_address() noexcept {
        reset();
        return &m_object;
    }

    /** Return the borrowed object, or nullptr for an empty handle. */
    [[nodiscard]]
    P get() const noexcept {
        return m_object;
    }

    /** Return true if the handle holds an object. */
    explicit operator bool() const noexcept {
        return m_object != nullptr;
    }

  private:
    P m_object = nullptr;
};

/** The event loop that runs every callback of hopd. */
using EventLoop = Handle<sd_event*, sd_event_unref>;

/** The system bus. Releasing it sends queued messages first, then closes the connection. */
using Bus = Handle<sd_bus*, sd_bus_flush_close_unref>;

/**
 * A socket watch, timer or deferred call. Releasing it disables the source first, so its
 * callback never runs again, even if the loop still holds a reference.
 */
using EventSource = Handle<sd_event_source*, sd_event_source_disable_unref>;

/** A pending D-Bus call or signal match. Releasing it cancels the callback. */
using BusSlot = Handle<sd_bus_slot*, sd_bus_slot_unref>;

/** A D-Bus method call or reply. Releasing the last reference wipes a message marked sensitive. */
using BusMessage = Handle<sd_bus_message*, sd_bus_message_unref>;

} // namespace hop::daemon::systemd

#endif // HOP_DAEMON_SRC_SYSTEMD_HANDLE_HPP
