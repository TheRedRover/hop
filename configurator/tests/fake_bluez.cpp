#include "fake_bluez.hpp"
#include "hop/systemd/managed_objects.hpp"
#include <cerrno>
#include <string_view>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

namespace hop::configurator::fake {
namespace {

inline constexpr std::string_view ADAPTER_PATH = "/org/bluez/hci0";

/** Leave the loop that runs the stop source. */
int on_stop(sd_event_source* source, int /*fd*/, std::uint32_t /*events*/, void* /*userdata*/) {
    return sd_event_exit(sd_event_source_get_event(source), 0);
}

/** Append one object with one interface, whose properties the caller appends next. */
int open_object(sd_bus_message* reply, const std::string& path, const char* interface) {
    int result = sd_bus_message_open_container(reply, 'e', "oa{sa{sv}}");
    if (result >= 0) {
        result = sd_bus_message_append(reply, "o", path.c_str());
    }

    if (result >= 0) {
        result = sd_bus_message_open_container(reply, 'a', "{sa{sv}}");
    }

    if (result >= 0) {
        result = sd_bus_message_open_container(reply, 'e', "sa{sv}");
    }

    if (result >= 0) {
        result = sd_bus_message_append(reply, "s", interface);
    }

    return result;
}

/** Close what open_object() opened. */
int close_object(sd_bus_message* reply) {
    int result = 0;
    for (int level = 0; level < 3 && result >= 0; ++level) {
        result = sd_bus_message_close_container(reply);
    }

    return result;
}

/** Append a device with its name, address, an unrelated property, and RSSI if in range. */
int append_device(sd_bus_message* reply, std::size_t index, const FakeBluezDevice& device) {
    const std::string path = std::string(ADAPTER_PATH) + "/dev_" + std::to_string(index);
    int result             = open_object(reply, path, "org.bluez.Device1");
    if (result >= 0) {
        result = sd_bus_message_open_container(reply, 'a', "{sv}");
    }

    if (result >= 0) {
        result = sd_bus_message_append(reply, "{sv}", "Paired", "b", 0);
    }

    if (result >= 0) {
        result = sd_bus_message_append(reply, "{sv}", "Name", "s", device.name.c_str());
    }

    if (result >= 0) {
        result = sd_bus_message_append(reply, "{sv}", "Address", "s", device.address.c_str());
    }

    if (result >= 0) {
        result =
            sd_bus_message_append(reply, "{sv}", "AddressType", "s", device.address_type.c_str());
    }

    if (result >= 0 && device.in_range) {
        result = sd_bus_message_append(reply, "{sv}", "RSSI", "n", -60);
    }

    if (result >= 0) {
        result = sd_bus_message_close_container(reply);
    }

    if (result >= 0) {
        result = close_object(reply);
    }

    return result;
}

} // namespace

FakeBluez::~FakeBluez() {
    stop();
}

bool FakeBluez::start() {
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

void FakeBluez::stop() {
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

void FakeBluez::add_device(FakeBluezDevice device) {
    const std::lock_guard lock(m_mutex);
    m_devices.push_back(std::move(device));
}

void FakeBluez::remove_device(const std::string& name) {
    const std::lock_guard lock(m_mutex);
    std::erase_if(m_devices, [&](const FakeBluezDevice& device) { return device.name == name; });
}

int FakeBluez::lists() const {
    const std::lock_guard lock(m_mutex);
    return m_lists;
}

std::vector<std::string> FakeBluez::disconnected() const {
    const std::lock_guard lock(m_mutex);
    return m_disconnected;
}

bool FakeBluez::wait_for_lists(int count, std::chrono::milliseconds timeout) {
    std::unique_lock lock(m_mutex);
    return m_listed.wait_for(lock, timeout, [&] { return m_lists >= count; });
}

void FakeBluez::serve(int fd, std::promise<int>& ready) {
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

int FakeBluez::on_call(sd_bus_message* call, void* userdata, sd_bus_error* /*error*/) {
    if (sd_bus_message_is_method_call(call, nullptr, nullptr) <= 0) {
        return 0;
    }

    auto* fake                    = static_cast<FakeBluez*>(userdata);
    const std::string_view member = sd_bus_message_get_member(call);

    if (member == "GetManagedObjects") {
        return fake->list_objects(call);
    }

    if (member == "SetDiscoveryFilter") {
        return fake->read_filter(call);
    }

    if (member == "StartDiscovery") {
        if (fake->refuse_discovery) {
            return sd_bus_reply_method_errorf(call, "org.bluez.Error.NotReady",
                                              "Resource Not Ready");
        }

        fake->discovering = true;
        return sd_bus_reply_method_return(call, "");
    }

    if (member == "Disconnect") {
        {
            const std::lock_guard lock(fake->m_mutex);
            fake->m_disconnected.emplace_back(sd_bus_message_get_path(call));
        }

        return sd_bus_reply_method_return(call, "");
    }

    if (member == "StopDiscovery") {
        fake->discovering = false;
        return sd_bus_reply_method_return(call, "");
    }

    return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_UNKNOWN_METHOD, "Not faked");
}

int FakeBluez::list_objects(sd_bus_message* call) {
    std::unique_lock lock(m_mutex);
    const int call_number = m_lists;
    ++m_lists;
    const std::vector<FakeBluezDevice> devices =
        discovering ? m_devices : std::vector<FakeBluezDevice>{};
    lock.unlock();
    m_listed.notify_all();

    if (fail_lists_from >= 0 && call_number >= fail_lists_from) {
        return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_FAILED, "Failed");
    }

    systemd::BusMessage reply;
    int result = sd_bus_message_new_method_return(call, reply.reset_and_get_address());
    if (result >= 0) {
        result = sd_bus_message_open_container(reply.get(), 'a', "{oa{sa{sv}}}");
    }

    if (result >= 0 && has_adapter) {
        result = open_object(reply.get(), std::string(ADAPTER_PATH), "org.bluez.Adapter1");
        if (result >= 0) {
            result = sd_bus_message_append(reply.get(), "a{sv}", 1, "Powered", "b", 1);
        }

        if (result >= 0) {
            result = close_object(reply.get());
        }
    }

    for (std::size_t i = 0; i < devices.size() && result >= 0; ++i) {
        result = append_device(reply.get(), i, devices[i]);
    }

    if (result >= 0) {
        result = sd_bus_message_close_container(reply.get());
    }

    if (result < 0) {
        return result;
    }

    return sd_bus_send(nullptr, reply.get(), nullptr);
}

int FakeBluez::read_filter(sd_bus_message* call) {
    const int result =
        hop::systemd::read_properties(call, [this](std::string_view name, sd_bus_message* value) {
            if (name != "Transport") {
                return sd_bus_message_skip(value, "v");
            }

            const char* text = nullptr;
            const int read   = sd_bus_message_read(value, "v", "s", &text);
            if (read >= 0) {
                transport_filter = text;
            }

            return read;
        });

    if (result < 0) {
        return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_INVALID_ARGS, "Bad filter");
    }

    return sd_bus_reply_method_return(call, "");
}

} // namespace hop::configurator::fake
