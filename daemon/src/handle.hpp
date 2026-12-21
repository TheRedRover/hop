#ifndef HOP_DAEMON_SRC_HANDLE_HPP
#define HOP_DAEMON_SRC_HANDLE_HPP

#include <utility>

namespace hop::daemon {

/**
 * Own one reference to a libsystemd object and release it before reuse or destruction.
 * Release is the matching unref function, such as sd_bus_message_unref.
 */
template <class T, auto Release> class Handle {
  public:
    /** Create an empty handle for an object that a C call will fill in through put(). */
    Handle() = default;
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    /** Release the object if one is still held. */
    ~Handle() {
        reset();
    }

    /** Release the object now. For a callback registration this cancels the callback. */
    void reset() noexcept {
        if (m_handle) {
            Release(std::exchange(m_handle, nullptr));
        }
    }

    /** Release any held object and return the address a C call fills with the new one. */
    [[nodiscard]]
    T** put() noexcept {
        reset();
        return &m_handle;
    }

    /** Return the borrowed object or nullptr for an empty handle. */
    [[nodiscard]]
    T* get() const noexcept {
        return m_handle;
    }

    /** Return true if the handle holds an object. */
    explicit operator bool() const noexcept {
        return m_handle != nullptr;
    }

  private:
    T* m_handle = nullptr;
};

} // namespace hop::daemon

#endif // HOP_DAEMON_SRC_HANDLE_HPP
