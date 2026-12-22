#include "fake_network_manager.hpp"
#include <cerrno>
#include <nm-dbus-interface.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

namespace hop::daemon::wifi::fake {
namespace {

/** Leave the loop that runs the stop source. */
int on_stop(sd_event_source* source, int /*fd*/, std::uint32_t /*events*/, void* /*userdata*/) {
    return sd_event_exit(sd_event_source_get_event(source), 0);
}

} // namespace

FakeNetworkManager::~FakeNetworkManager() {
    stop();
}

bool FakeNetworkManager::start() {
    int fds[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds) < 0) {
        return false;
    }

    m_stop_fd = eventfd(0, EFD_CLOEXEC);
    if (m_stop_fd < 0) {
        close(fds[0]);
        close(fds[1]);
        return false;
    }

    // The thread reports whether its server is ready, so no call can reach a half-built fake.
    std::promise<int> ready;
    std::future<int> started = ready.get_future();
    m_thread =
        std::thread([this, fd = fds[0], ready = std::move(ready)]() mutable { serve(fd, ready); });
    if (started.get() < 0) {
        close(fds[1]);
        return false;
    }

    if (sd_bus_new(m_client.reset_and_get_address()) < 0) {
        close(fds[1]);
        return false;
    }

    return sd_bus_set_fd(m_client.get(), fds[1], fds[1]) >= 0 && sd_bus_start(m_client.get()) >= 0;
}

void FakeNetworkManager::stop() {
    if (m_thread.joinable()) {
        // Adding 1 to a fresh eventfd cannot fail, and the write wakes the loop to exit.
        const std::uint64_t wake = 1;
        [[maybe_unused]]
        const ssize_t written = write(m_stop_fd, &wake, sizeof wake);
        m_thread.join();
    }

    if (m_stop_fd >= 0) {
        close(m_stop_fd);
        m_stop_fd = -1;
    }
}

void FakeNetworkManager::serve(int fd, std::promise<int>& ready) {
    // Declared in this order, so the bus detaches from the loop before the loop goes away.
    systemd::EventLoop loop;
    systemd::Handle<sd_bus*, sd_bus_close_unref> bus;
    systemd::EventSource stop_source;

    sd_id128_t id{};
    int result = sd_event_new(loop.reset_and_get_address());
    if (result >= 0) {
        result = sd_id128_randomize(&id);
    }

    if (result >= 0) {
        result = sd_bus_new(bus.reset_and_get_address());
    }

    if (result >= 0) {
        result = sd_bus_set_fd(bus.get(), fd, fd);
    }

    if (result >= 0) {
        result = sd_bus_set_server(bus.get(), 1, id);
    }

    // A fallback at "/" receives calls to every object path.
    if (result >= 0) {
        result = sd_bus_add_fallback(bus.get(), nullptr, "/", on_call, this);
    }

    if (result >= 0) {
        result = sd_bus_start(bus.get());
    }

    if (result >= 0) {
        result = sd_bus_attach_event(bus.get(), loop.get(), 0);
    }

    if (result >= 0) {
        result = sd_event_add_io(loop.get(), stop_source.reset_and_get_address(), m_stop_fd,
                                 EPOLLIN, on_stop, nullptr);
    }

    ready.set_value(result);
    if (result >= 0) {
        sd_event_loop(loop.get());
    }
}

int FakeNetworkManager::on_call(sd_bus_message* call, void* userdata, sd_bus_error* /*error*/) {
    if (sd_bus_message_is_method_call(call, nullptr, nullptr) <= 0) {
        return 0;
    }

    const auto* fake              = static_cast<const FakeNetworkManager*>(userdata);
    const std::string_view member = sd_bus_message_get_member(call);
    const std::string_view path   = sd_bus_message_get_path(call);

    if (member == "GetDevices" && path == NM_DBUS_PATH) {
        return fake->list_devices(call);
    }

    if (member == "Get") {
        return fake->read_property(call, path);
    }

    return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_UNKNOWN_METHOD, "Not faked");
}

int FakeNetworkManager::list_devices(sd_bus_message* call) const {
    systemd::BusMessage reply;
    int result = sd_bus_message_new_method_return(call, reply.reset_and_get_address());
    if (result < 0) {
        return result;
    }

    result = sd_bus_message_open_container(reply.get(), 'a', "o");
    for (const FakeDevice& device : devices) {
        if (result >= 0) {
            result = sd_bus_message_append(reply.get(), "o", device.path.c_str());
        }
    }

    if (result >= 0) {
        result = sd_bus_message_close_container(reply.get());
    }

    if (result < 0) {
        return result;
    }

    return sd_bus_send(nullptr, reply.get(), nullptr);
}

int FakeNetworkManager::read_property(sd_bus_message* call, std::string_view path) const {
    const char* interface = nullptr;
    const char* name      = nullptr;
    const int result      = sd_bus_message_read(call, "ss", &interface, &name);
    if (result < 0) {
        return result;
    }

    for (const FakeDevice& device : devices) {
        if (device.path != path || std::string_view(name) != "DeviceType") {
            continue;
        }

        if (!device.type_readable) {
            return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_ACCESS_DENIED, "Denied");
        }

        return sd_bus_reply_method_return(call, "v", "u", device.type);
    }

    return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_UNKNOWN_PROPERTY, "Not faked");
}

} // namespace hop::daemon::wifi::fake
