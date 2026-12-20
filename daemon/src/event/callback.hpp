#ifndef HOP_DAEMON_SRC_EVENT_CALLBACK_HPP
#define HOP_DAEMON_SRC_EVENT_CALLBACK_HPP

#include <cstdint>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>

/**
 * Turn member functions into sd-event and sd-bus callbacks.
 *
 * sd-event and sd-bus call plain functions with a void* userdata. Register the object as
 * userdata and one of these templates as the callback, for example
 * io_handler<&Connection::on_readable>. The template casts userdata back to the class of the
 * member function and calls it with the arguments it needs. A member with the wrong signature
 * does not compile.
 */
namespace hop::daemon::event {
namespace detail {

/** The class that a pointer to a member function belongs to. */
template <typename Method> struct ClassOf;

template <typename T, typename R, typename... Args> struct ClassOf<R (T::*)(Args...)> {
    using Type = T;
};

template <typename T, typename R, typename... Args> struct ClassOf<R (T::*)(Args...) const> {
    using Type = const T;
};

template <auto Method> using Object = typename ClassOf<decltype(Method)>::Type;

} // namespace detail

/** Call void T::method(int fd) when a watched file descriptor is ready. */
template <auto Method> int io_handler(sd_event_source*, int fd, std::uint32_t, void* userdata) {
    (static_cast<detail::Object<Method>*>(userdata)->*Method)(fd);
    return 0;
}

/** Call void T::method() when a timer expires. */
template <auto Method> int time_handler(sd_event_source*, std::uint64_t, void* userdata) {
    (static_cast<detail::Object<Method>*>(userdata)->*Method)();
    return 0;
}

/** Call void T::method(sd_bus_message*) for a reply, a signal or an incoming method call. */
template <auto Method> int bus_handler(sd_bus_message* message, void* userdata, sd_bus_error*) {
    (static_cast<detail::Object<Method>*>(userdata)->*Method)(message);
    return 0;
}

/** Call int T::method(sd_bus_message* reply) const to append a property value. */
template <auto Method>
int property_getter(sd_bus*, const char*, const char*, const char*, sd_bus_message* reply,
                    void* userdata, sd_bus_error*) {
    return (static_cast<detail::Object<Method>*>(userdata)->*Method)(reply);
}

} // namespace hop::daemon::event

#endif // HOP_DAEMON_SRC_EVENT_CALLBACK_HPP
