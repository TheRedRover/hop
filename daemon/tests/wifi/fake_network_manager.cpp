#include "fake_network_manager.hpp"
#include "wifi/profile_settings.hpp"
#include <algorithm>
#include <cerrno>
#include <ctime>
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

/** Find connection.uuid inside one group's settings, a{sv}. */
int read_uuid_setting(sd_bus_message* call, std::string& uuid) {
    int result = sd_bus_message_enter_container(call, 'a', "{sv}");
    if (result < 0) {
        return result;
    }

    while ((result = sd_bus_message_enter_container(call, 'e', "sv")) > 0) {
        const char* key = nullptr;
        result          = sd_bus_message_read(call, "s", &key);
        if (result >= 0 && std::string_view(key) == "uuid") {
            const char* value = nullptr;
            result            = sd_bus_message_read(call, "v", "s", &value);
            if (result >= 0) {
                uuid = value;
            }
        } else if (result >= 0) {
            result = sd_bus_message_skip(call, "v");
        }

        if (result >= 0) {
            result = sd_bus_message_exit_container(call);
        }

        if (result < 0) {
            return result;
        }
    }

    if (result < 0) {
        return result;
    }

    return sd_bus_message_exit_container(call);
}

/** Find the profile UUID in the settings of an activation request, a{sa{sv}}. */
int read_profile_uuid(sd_bus_message* call, std::string& uuid) {
    int result = sd_bus_message_enter_container(call, 'a', "{sa{sv}}");
    if (result < 0) {
        return result;
    }

    while ((result = sd_bus_message_enter_container(call, 'e', "sa{sv}")) > 0) {
        const char* group = nullptr;
        result            = sd_bus_message_read(call, "s", &group);
        if (result >= 0 && std::string_view(group) == "connection") {
            result = read_uuid_setting(call, uuid);
        } else if (result >= 0) {
            result = sd_bus_message_skip(call, "a{sv}");
        }

        if (result >= 0) {
            result = sd_bus_message_exit_container(call);
        }

        if (result < 0) {
            return result;
        }
    }

    if (result < 0) {
        return result;
    }

    return sd_bus_message_exit_container(call);
}

/** Find the persist option of an activation request, a{sv}. */
int read_persist(sd_bus_message* call, std::string& persist) {
    int result = sd_bus_message_enter_container(call, 'a', "{sv}");
    if (result < 0) {
        return result;
    }

    while ((result = sd_bus_message_enter_container(call, 'e', "sv")) > 0) {
        const char* key = nullptr;
        result          = sd_bus_message_read(call, "s", &key);
        if (result >= 0 && std::string_view(key) == "persist") {
            const char* value = nullptr;
            result            = sd_bus_message_read(call, "v", "s", &value);
            if (result >= 0) {
                persist = value;
            }
        } else if (result >= 0) {
            result = sd_bus_message_skip(call, "v");
        }

        if (result >= 0) {
            result = sd_bus_message_exit_container(call);
        }

        if (result < 0) {
            return result;
        }
    }

    if (result < 0) {
        return result;
    }

    return sd_bus_message_exit_container(call);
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

    // Without a bus daemon nobody stamps the sender, but hopd matches signals by it.
    if (result >= 0) {
        result = sd_bus_set_sender(bus.get(), NM_DBUS_SERVICE);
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

    m_server = bus.get();
    m_loop   = loop.get();
    ready.set_value(result);
    if (result >= 0) {
        sd_event_loop(loop.get());
    }

    m_server = nullptr;
    m_loop   = nullptr;
}

int FakeNetworkManager::on_call(sd_bus_message* call, void* userdata, sd_bus_error* /*error*/) {
    if (sd_bus_message_is_method_call(call, nullptr, nullptr) <= 0) {
        return 0;
    }

    auto* fake                    = static_cast<FakeNetworkManager*>(userdata);
    const std::string_view member = sd_bus_message_get_member(call);
    const std::string_view path   = sd_bus_message_get_path(call);

    if (member == "GetDevices" && path == NM_DBUS_PATH) {
        return fake->list_devices(call);
    }

    if (member == "ListConnections" && path == NM_DBUS_PATH_SETTINGS) {
        return fake->list_profiles(call);
    }

    if (member == "GetSettings") {
        return fake->read_settings(call, path);
    }

    if (member == "Get") {
        return fake->read_property(call, path);
    }

    if (member == "AddAndActivateConnection2" && path == NM_DBUS_PATH) {
        return fake->activate(call);
    }

    if (member == "Update2" && path == PROFILE_PATH) {
        std::uint32_t flags = 0;
        const int result    = sd_bus_message_skip(call, "a{sa{sv}}");
        if (result < 0 || sd_bus_message_read(call, "u", &flags) < 0) {
            return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_INVALID_ARGS, "Bad Update2");
        }

        if (fake->refuse_save) {
            return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_ACCESS_DENIED, "Denied");
        }

        fake->profile_saved = (flags & NM_SETTINGS_UPDATE2_FLAG_TO_DISK) != 0;
        return sd_bus_reply_method_return(call, "a{sv}", 0);
    }

    if (member == "Delete" && path != PROFILE_PATH) {
        return fake->delete_profile(call, path);
    }

    if (member == "Delete") {
        if (fake->refuse_delete) {
            return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_ACCESS_DENIED, "Denied");
        }

        fake->profile_exists  = false;
        fake->profile_deleted = true;
        return sd_bus_reply_method_return(call, "");
    }

    return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_UNKNOWN_METHOD, "Not faked");
}

int FakeNetworkManager::on_scheduled(sd_event_source* /*source*/, std::uint64_t /*usec*/,
                                     void* userdata) {
    const auto* scheduled = static_cast<const Scheduled*>(userdata);
    scheduled->fake->emit_state(scheduled->device, scheduled->change);
    return 0;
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

int FakeNetworkManager::list_profiles(sd_bus_message* call) const {
    if (refuse_list_profiles) {
        return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_ACCESS_DENIED, "Denied");
    }

    systemd::BusMessage reply;
    int result = sd_bus_message_new_method_return(call, reply.reset_and_get_address());
    if (result < 0) {
        return result;
    }

    result = sd_bus_message_open_container(reply.get(), 'a', "o");
    for (const FakeProfile& profile : profiles) {
        if (result >= 0) {
            result = sd_bus_message_append(reply.get(), "o", profile.path.c_str());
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

int FakeNetworkManager::read_property(sd_bus_message* call, std::string_view path) {
    const char* interface = nullptr;
    const char* name      = nullptr;
    const int result      = sd_bus_message_read(call, "ss", &interface, &name);
    if (result < 0) {
        return result;
    }

    const std::string_view property = name;
    if (property == "ActiveConnection") {
        ++active_connection_reads;
        if (refuse_active_connection) {
            return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_ACCESS_DENIED, "Denied");
        }

        // The signal goes out first, so hopd sees the disconnect before the stale answer.
        if (disconnect_during_check) {
            emit_state(std::string(path), {NM_DEVICE_STATE_DISCONNECTED});
        }

        return sd_bus_reply_method_return(call, "v", "o", active_connection.c_str());
    }

    for (const FakeProfile& profile : profiles) {
        if (profile.path != path || property != "Flags") {
            continue;
        }

        if (!profile.readable) {
            return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_ACCESS_DENIED, "Denied");
        }

        const std::uint32_t flags = profile.saved ? 0 : NM_SETTINGS_CONNECTION_FLAG_UNSAVED;
        return sd_bus_reply_method_return(call, "v", "u", flags);
    }

    for (const FakeDevice& device : devices) {
        if (device.path != path || property != "DeviceType") {
            continue;
        }

        if (!device.type_readable) {
            return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_ACCESS_DENIED, "Denied");
        }

        return sd_bus_reply_method_return(call, "v", "u", device.type);
    }

    return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_UNKNOWN_PROPERTY, "Not faked");
}

int FakeNetworkManager::read_settings(sd_bus_message* call, std::string_view path) const {
    const auto profile = std::ranges::find(profiles, path, &FakeProfile::path);
    if (profile == profiles.end()) {
        return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_UNKNOWN_OBJECT, "No such profile");
    }

    systemd::BusMessage reply;
    int result = sd_bus_message_new_method_return(call, reply.reset_and_get_address());
    if (result < 0) {
        return result;
    }

    // Another group comes first, and another user data entry precedes the mark, as in real
    // settings, so hopd has to skip what it does not need.
    result = sd_bus_message_open_container(reply.get(), 'a', "{sa{sv}}");
    if (result >= 0) {
        result =
            sd_bus_message_append(reply.get(), "{sa{sv}}", "connection", 1, "id", "s", "Office");
    }

    if (result >= 0 && !profile->owner.empty()) {
        result = sd_bus_message_append(reply.get(), "{sa{sv}}", "user", 1, "data", "a{ss}", 2,
                                       "note", "kept", OWNER_KEY.data(), profile->owner.c_str());
    }

    if (result >= 0) {
        result = sd_bus_message_close_container(reply.get());
    }

    if (result < 0) {
        return result;
    }

    return sd_bus_send(nullptr, reply.get(), nullptr);
}

int FakeNetworkManager::delete_profile(sd_bus_message* call, std::string_view path) {
    const auto profile = std::ranges::find(profiles, path, &FakeProfile::path);
    if (profile == profiles.end()) {
        return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_UNKNOWN_OBJECT, "No such profile");
    }

    if (!profile->deletable) {
        return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_ACCESS_DENIED, "Denied");
    }

    deleted_profiles.push_back(profile->path);
    profiles.erase(profile);
    return sd_bus_reply_method_return(call, "");
}

int FakeNetworkManager::activate(sd_bus_message* call) {
    std::string uuid;
    if (read_profile_uuid(call, uuid) < 0 || uuid.empty()) {
        return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_INVALID_ARGS, "Missing UUID");
    }

    profile_uuids.push_back(uuid);

    const char* device       = nullptr;
    const char* access_point = nullptr;
    if (sd_bus_message_read(call, "oo", &device, &access_point) < 0 ||
        read_persist(call, persist) < 0) {
        return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_INVALID_ARGS, "Bad options");
    }

    activated_device = device;

    if (refuse_activation) {
        return sd_bus_reply_method_errorf(call, "org.freedesktop.NetworkManager.PermissionDenied",
                                          "Not allowed");
    }

    profile_exists = true;
    if (lose_activation_reply) {
        return sd_bus_reply_method_errorf(call, SD_BUS_ERROR_NO_REPLY, "No reply");
    }
    if (missing_activation_path) {
        return sd_bus_reply_method_return(call, "ooa{sv}", PROFILE_PATH.data(), "/", 0);
    }
    const int result =
        sd_bus_reply_method_return(call, "ooa{sv}", PROFILE_PATH.data(), ACTIVATION_PATH.data(), 0);
    if (result < 0) {
        return result;
    }

    // The reply is queued first, so hopd learns its activation before any of these signals.
    for (const StateChange& change : states_after_activation) {
        if (change.after.count() == 0) {
            emit_state(activated_device, change);
            continue;
        }

        // A deque keeps every element in place, so the timer can point at it.
        Scheduled& scheduled = m_scheduled.emplace_back(this, activated_device, change);
        const auto delay =
            std::chrono::duration_cast<std::chrono::microseconds>(change.after).count();
        // An accuracy of 1 ms keeps the signal from arriving up to 250 ms late.
        sd_event_add_time_relative(m_loop, nullptr, CLOCK_MONOTONIC, delay, 1000, on_scheduled,
                                   &scheduled);
    }

    return result;
}

void FakeNetworkManager::emit_state(const std::string& device, const StateChange& change) {
    sd_bus_emit_signal(m_server, device.c_str(), NM_DBUS_INTERFACE_DEVICE, "StateChanged", "uuu",
                       change.state, 0U, change.reason);
}

} // namespace hop::daemon::wifi::fake
