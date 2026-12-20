#ifndef HOP_DAEMON_SRC_EVENT_REGISTRATION_HPP
#define HOP_DAEMON_SRC_EVENT_REGISTRATION_HPP

#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>
#include <utility>

namespace hop::daemon::event {

/** Own one systemd callback registration, cancelling it before reuse or destruction. */
template <class T, auto Release> class Registration {
  public:
    Registration() = default;
    Registration(const Registration&) = delete;
    Registration& operator=(const Registration&) = delete;

    ~Registration() {
        reset();
    }

    /** Cancel a pending callback, including any associated socket watch. */
    void reset() noexcept {
        if (m_handle) {
            Release(std::exchange(m_handle, nullptr));
        }
    }

    /** Supply an empty output slot to sd-bus or sd-event. */
    [[nodiscard]]
    T** put() noexcept {
        reset();
        return &m_handle;
    }

    /** Borrow the active registration. */
    [[nodiscard]]
    T* get() const noexcept {
        return m_handle;
    }

    explicit operator bool() const noexcept {
        return m_handle != nullptr;
    }

  private:
    T* m_handle = nullptr;
};

using BusSlot = Registration<sd_bus_slot, sd_bus_slot_unref>;
using Source = Registration<sd_event_source, sd_event_source_disable_unref>;

} // namespace hop::daemon::event

#endif // HOP_DAEMON_SRC_EVENT_REGISTRATION_HPP
