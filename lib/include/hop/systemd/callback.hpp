#ifndef HOP_LIB_INCLUDE_HOP_SYSTEMD_CALLBACK_HPP
#define HOP_LIB_INCLUDE_HOP_SYSTEMD_CALLBACK_HPP

#include <cstdint>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>
#include <type_traits>

/**
 * Turn member functions into sd-event and sd-bus callbacks.
 *
 * libsystemd calls plain C functions with a void* userdata. Register the object as userdata and
 * one of these templates as the callback, for example bus_handler<&NetworkManager::on_reply>.
 * The template casts userdata back to the method's class and calls the method. A method with
 * the wrong signature does not compile.
 */
namespace hop::systemd {
namespace detail {

/**
 * The class that a pointer to a method belongs to. Only the specialization below is defined:
 * matching void (NetworkManager::*)(sd_bus_message*) against R (T::*)(Args...) gives
 * T = NetworkManager.
 */
template <typename Method>
struct ClassOf;

template <typename T, typename R, typename... Args>
struct ClassOf<R (T::*)(Args...)> {
    using Type = T;
};

/** The class of the method passed as a template argument. */
template <auto Method>
using Object = typename ClassOf<decltype(Method)>::Type;

} // namespace detail

/** Call void T::method() when a timer expires. */
template <auto Method>
int time_handler(sd_event_source* /*source*/, std::uint64_t /*usec*/, void* userdata) {
    (static_cast<detail::Object<Method>*>(userdata)->*Method)();
    return 0;
}

/**
 * Call void T::method(int fd) when a watched descriptor becomes ready or hangs up. A method that
 * also takes std::uint32_t events gets the epoll events, for a descriptor watched for more than
 * one of them.
 */
template <auto Method>
int io_handler(sd_event_source* /*source*/, int fd, std::uint32_t events, void* userdata) {
    auto* object = static_cast<detail::Object<Method>*>(userdata);
    if constexpr (std::is_invocable_v<decltype(Method), decltype(object), int, std::uint32_t>) {
        (object->*Method)(fd, events);
    } else {
        (object->*Method)(fd);
    }

    return 0;
}

/** Call void T::method(sd_bus_message*) for a method reply or a signal. */
template <auto Method>
int bus_handler(sd_bus_message* message, void* userdata, sd_bus_error* /*error*/) {
    (static_cast<detail::Object<Method>*>(userdata)->*Method)(message);
    return 0;
}

/**
 * Call void T::method(sd_bus_message* call) when a peer calls a method of an exported object.
 * The method replies itself, now or later. Returning 1 tells sd-bus that the call is handled;
 * after 0 it would answer the caller with an unknown method error.
 */
template <auto Method>
int method_handler(sd_bus_message* call, void* userdata, sd_bus_error* /*error*/) {
    (static_cast<detail::Object<Method>*>(userdata)->*Method)(call);
    return 1;
}

/** Call int T::method(sd_bus_message* reply) when a peer reads a property of an exported object. */
template <auto Method>
int property_getter(sd_bus* /*bus*/, const char* /*path*/, const char* /*interface*/,
                    const char* /*property*/, sd_bus_message* reply, void* userdata,
                    sd_bus_error* /*error*/) {
    return (static_cast<detail::Object<Method>*>(userdata)->*Method)(reply);
}

} // namespace hop::systemd

#endif // HOP_LIB_INCLUDE_HOP_SYSTEMD_CALLBACK_HPP
