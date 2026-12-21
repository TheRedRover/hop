#include "wifi/network_manager.hpp"
#include "event/callback.hpp"
#include "hop/log/log.hpp"
#include "wifi/failure_reason.hpp"
#include "wifi/nm_abi.hpp"
#include "wifi/profile_settings.hpp"
#include <cerrno>
#include <ctime>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <uuid/uuid.h>
#include <vector>

namespace hop::daemon::wifi {
namespace {

using hop::provisioning::ResultCode;

// sd-bus takes C strings. These views come from literals, so data() is null-terminated.
inline constexpr std::string_view SERVICE = "org.freedesktop.NetworkManager";
inline constexpr std::string_view MANAGER_PATH = "/org/freedesktop/NetworkManager";
inline constexpr std::string_view MANAGER_INTERFACE = "org.freedesktop.NetworkManager";
inline constexpr std::string_view DEVICE_INTERFACE = "org.freedesktop.NetworkManager.Device";
inline constexpr std::string_view PROPERTIES_INTERFACE = "org.freedesktop.DBus.Properties";
inline constexpr std::string_view SETTINGS_PATH = "/org/freedesktop/NetworkManager/Settings";
inline constexpr std::string_view SETTINGS_INTERFACE = "org.freedesktop.NetworkManager.Settings";
inline constexpr std::string_view PROFILE_INTERFACE =
    "org.freedesktop.NetworkManager.Settings.Connection";

/** Log a failed D-Bus call without the message that carried it. */
void log_error(std::string_view operation, const sd_bus_error* error) {
    log::message(LOG_ERR, operation, error->message ? error->message : error->name);
}

/** Read an array of object paths, ao. */
int read_paths(sd_bus_message* message, std::vector<std::string>& paths) {
    int result = sd_bus_message_enter_container(message, 'a', "o");
    if (result < 0) {
        return result;
    }

    const char* path = nullptr;
    while ((result = sd_bus_message_read(message, "o", &path)) > 0) {
        paths.emplace_back(path);
    }

    if (result < 0) {
        return result;
    }

    return sd_bus_message_exit_container(message);
}

/** Return true for an in-memory profile with the hopd owner mark. Log and skip on errors. */
bool is_stale_candidate(sd_bus* bus, const std::string& path) {
    sd_bus_error bus_error = SD_BUS_ERROR_NULL;
    int unsaved = 0;
    int result =
        sd_bus_get_property_trivial(bus, SERVICE.data(), path.c_str(), PROFILE_INTERFACE.data(),
                                    "Unsaved", &bus_error, 'b', &unsaved);
    if (result < 0) {
        log_error("Cannot check whether a Wi-Fi profile is saved: ", &bus_error);
        sd_bus_error_free(&bus_error);
        return false;
    }

    if (!unsaved) {
        return false;
    }

    sd_bus_message* reply = nullptr;
    result = sd_bus_call_method(bus, SERVICE.data(), path.c_str(), PROFILE_INTERFACE.data(),
                                "GetSettings", &bus_error, &reply, "");
    if (result < 0) {
        log_error("Cannot read Wi-Fi profile settings: ", &bus_error);
        sd_bus_error_free(&bus_error);
        return false;
    }

    result = has_owner_mark(reply);
    sd_bus_message_unref(reply);
    if (result < 0) {
        log::failure("Cannot read Wi-Fi profile settings: ", result);
        return false;
    }

    return result > 0;
}

} // namespace

std::unique_ptr<NetworkManager> NetworkManager::create(sd_bus* bus, sd_event* event, int& error,
                                                       Timeouts timeouts) {
    sd_bus_error bus_error = SD_BUS_ERROR_NULL;
    sd_bus_message* reply = nullptr;

    error = sd_bus_call_method(bus, SERVICE.data(), MANAGER_PATH.data(), MANAGER_INTERFACE.data(),
                               "GetDevices", &bus_error, &reply, "");
    if (error < 0) {
        log_error("Cannot list network devices: ", &bus_error);
        sd_bus_error_free(&bus_error);
        return nullptr;
    }

    std::vector<std::string> paths;
    error = read_paths(reply, paths);
    sd_bus_message_unref(reply);
    if (error < 0) {
        return nullptr;
    }

    std::string device;
    for (const std::string& path : paths) {
        std::uint32_t type = 0;
        const int result =
            sd_bus_get_property_trivial(bus, SERVICE.data(), path.c_str(), DEVICE_INTERFACE.data(),
                                        "DeviceType", &bus_error, 'u', &type);
        if (result < 0) {
            // Skipping an unknown device could make two Wi-Fi adapters look like one.
            log_error("Cannot read DeviceType for " + path + ": ", &bus_error);
            sd_bus_error_free(&bus_error);
            error = result;
            return nullptr;
        }

        if (type != nm::NM_DEVICE_TYPE_WIFI) {
            continue;
        }

        if (!device.empty()) {
            log::message(LOG_ERR, "Cannot select a Wi-Fi device: multiple adapters found");
            error = -ENOTUNIQ;
            return nullptr;
        }

        device = path;
    }

    if (device.empty()) {
        error = -ENODEV;
        return nullptr;
    }

    log::message(LOG_DEBUG, "Wi-Fi device: ", device);
    return std::unique_ptr<NetworkManager>(
        new NetworkManager(bus, event, std::move(device), timeouts));
}

NetworkManager::NetworkManager(sd_bus* bus, sd_event* event, std::string device, Timeouts timeouts)
    : m_bus(bus), m_event(event), m_device(std::move(device)), m_timeouts(timeouts) {}

int NetworkManager::delete_stale_candidates() {
    sd_bus_error bus_error = SD_BUS_ERROR_NULL;
    sd_bus_message* reply = nullptr;
    int result =
        sd_bus_call_method(m_bus, SERVICE.data(), SETTINGS_PATH.data(), SETTINGS_INTERFACE.data(),
                           "ListConnections", &bus_error, &reply, "");
    if (result < 0) {
        log_error("Cannot list Wi-Fi profiles: ", &bus_error);
        sd_bus_error_free(&bus_error);
        return result;
    }

    std::vector<std::string> paths;
    result = read_paths(reply, paths);
    sd_bus_message_unref(reply);
    if (result < 0) {
        return result;
    }

    for (const std::string& path : paths) {
        if (!is_stale_candidate(m_bus, path)) {
            continue;
        }

        result = sd_bus_call_method(m_bus, SERVICE.data(), path.c_str(), PROFILE_INTERFACE.data(),
                                    "Delete", &bus_error, nullptr, "");
        if (result < 0) {
            log_error("Cannot delete a stale Wi-Fi candidate: ", &bus_error);
            sd_bus_error_free(&bus_error);
            continue;
        }

        log::message(LOG_NOTICE, "Deleted a Wi-Fi candidate left by an earlier run: ", path);
    }

    return 0;
}

bool NetworkManager::start_async(const hop::wifi::WifiCredentials& credentials,
                                 Callbacks callbacks) {
    ConnectionUuid uuid{};
    uuid_generate_random(uuid.data());
    return start_with_uuid_async(uuid, credentials, std::move(callbacks));
}

bool NetworkManager::start_with_uuid_async(ConnectionUuid uuid,
                                           const hop::wifi::WifiCredentials& credentials,
                                           Callbacks callbacks) {
    if (m_operation) {
        return false;
    }

    m_operation.emplace();

    sd_bus_message* call = nullptr;
    int result =
        sd_bus_message_new_method_call(m_bus, &call, SERVICE.data(), MANAGER_PATH.data(),
                                       MANAGER_INTERFACE.data(), "AddAndActivateConnection2");
    if (result >= 0) {
        result = append_profile_settings(call, credentials, uuid);
    }

    // "/" lets NetworkManager choose the access point. The profile stays in memory until it works.
    if (result >= 0) {
        result = sd_bus_message_append(call, "ooa{sv}", m_device.c_str(), "/", 1, "persist", "s",
                                       "memory");
    }

    // Queue the signal match first so it is in place when activation starts.
    if (result >= 0) {
        result = sd_bus_match_signal_async(
            m_bus, m_operation->state_match.put(), SERVICE.data(), m_device.c_str(),
            DEVICE_INTERFACE.data(), "StateChanged",
            event::bus_handler<&NetworkManager::on_device_state>, nullptr, this);
    }

    if (result >= 0) {
        result =
            sd_bus_call_async(m_bus, m_operation->pending_call.put(), call,
                              event::bus_handler<&NetworkManager::on_activation_started>, this, 0);
    }

    if (result >= 0) {
        result = sd_event_add_time_relative(m_event, m_operation->timer.put(), CLOCK_MONOTONIC,
                                            m_timeouts.connection.count(), 0,
                                            event::time_handler<&NetworkManager::on_timeout>, this);
    }

    // The sensitive message buffer is wiped when its last reference is released.
    sd_bus_message_unref(call);

    if (result < 0) {
        log::failure("Cannot request the Wi-Fi connection: ", result);
        m_operation.reset();
        return false;
    }

    m_operation->callbacks = std::move(callbacks);
    return true;
}

void NetworkManager::on_activation_started(sd_bus_message* reply) {
    m_operation->pending_call.reset();

    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        log_error("NetworkManager rejected the Wi-Fi connection: ", error);
        if (sd_bus_error_has_name(error, SD_BUS_ERROR_NO_REPLY) ||
            sd_bus_error_has_name(error, SD_BUS_ERROR_DISCONNECTED)) {
            report_unresolved();
        } else {
            release_and_report(ResultCode::AssociationFailed);
        }
        return;
    }

    const char* profile_path = nullptr;
    const char* activation_path = nullptr;
    const int result = sd_bus_message_read(reply, "oo", &profile_path, &activation_path);
    if (result <= 0 || std::string_view(profile_path) == "/" ||
        std::string_view(activation_path) == "/") {
        log::failure("Cannot read the Wi-Fi activation paths: ", result < 0 ? result : -EBADMSG);
        report_unresolved();
        return;
    }

    m_operation->profile_path = profile_path;
    m_operation->activation_path = activation_path;
    log::message(LOG_DEBUG, "Wi-Fi profile: ", m_operation->profile_path);
}

void NetworkManager::on_device_state(sd_bus_message* signal) {
    std::uint32_t state = 0;
    std::uint32_t previous = 0;
    std::uint32_t reason = 0;
    if (sd_bus_message_read(signal, "uuu", &state, &previous, &reason) < 0) {
        return;
    }

    log::message(LOG_DEBUG, "Wi-Fi device state: ",
                 std::to_string(previous) + " -> " + std::to_string(state) + ", reason " +
                     std::to_string(reason));

    // Until AddAndActivateConnection2 replies, signals can belong to the previous connection.
    if (m_operation->activation_path.empty()) {
        return;
    }

    // Only verification calls run while we still watch this activation. A disconnect
    // invalidates their replies, even if the device immediately reconnects.
    if (m_operation->pending_call) {
        if (state != nm::NM_DEVICE_STATE_ACTIVATED) {
            fail_async(ResultCode::Interrupted);
        }

        return;
    }

    // Each NEED_AUTH signal starts a fresh grace period. Other states cancel it.
    m_operation->secrets_timer.reset();

    if (state == nm::NM_DEVICE_STATE_ACTIVATED) {
        request_active_connection_async();
    } else if (state == nm::NM_DEVICE_STATE_NEED_AUTH) {
        const int result = start_secrets_timer_async();
        if (result < 0) {
            log::failure("Cannot start the Wi-Fi timer: ", result);
            fail_async(ResultCode::AuthenticationFailed);
        }
    } else if (state == nm::NM_DEVICE_STATE_FAILED) {
        fail_async(result_for_device_failure(reason));
    }
}

void NetworkManager::request_active_connection_async() {
    const int result =
        sd_bus_call_method_async(m_bus, m_operation->pending_call.put(), SERVICE.data(),
                                 m_device.c_str(), PROPERTIES_INTERFACE.data(), "Get",
                                 event::bus_handler<&NetworkManager::verify_active_connection>,
                                 this, "ss", DEVICE_INTERFACE.data(), "ActiveConnection");
    if (result < 0) {
        log::failure("Cannot request ActiveConnection: ", result);
        fail_async(ResultCode::Interrupted);
    }
}

void NetworkManager::verify_active_connection(sd_bus_message* reply) {
    // The candidate path came from NetworkManager itself, so deleting it is safe either way.
    const char* path = nullptr;
    const int result = sd_bus_message_read(reply, "v", "o", &path);
    if (result <= 0) {
        log::failure("Cannot read ActiveConnection: ", result < 0 ? result : -EBADMSG);
        fail_async(ResultCode::Interrupted);
        return;
    }

    // ACTIVATED may belong to another profile that the device switched to meanwhile.
    // The profile requires IPv4, so our activation is complete only with an address.
    if (m_operation->activation_path != path) {
        fail_async(ResultCode::Interrupted);
        return;
    }

    save_profile_async();
}

void NetworkManager::save_profile_async() {
    m_operation->state_match.reset();

    const int result = sd_bus_call_method_async(
        m_bus, m_operation->pending_call.put(), SERVICE.data(), m_operation->profile_path.c_str(),
        PROFILE_INTERFACE.data(), "Update2", event::bus_handler<&NetworkManager::on_profile_saved>,
        this, "a{sa{sv}}ua{sv}", 0, nm::NM_SETTINGS_UPDATE2_FLAG_TO_DISK, 0);
    if (result < 0) {
        log::failure("Cannot save the Wi-Fi profile: ", result);
        fail_async(ResultCode::AssociationFailed);
    }
}

void NetworkManager::on_profile_saved(sd_bus_message* reply) {
    // A working connection is still a failed setup if the profile cannot survive a reboot.
    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        log_error("Cannot save the Wi-Fi profile: ", error);
        fail_async(ResultCode::AssociationFailed);
        return;
    }

    log::message(LOG_INFO, "Connected to Wi-Fi");
    release_and_report(std::nullopt);
}

int NetworkManager::start_secrets_timer_async() {
    return sd_event_add_time_relative(m_event, m_operation->secrets_timer.put(), CLOCK_MONOTONIC,
                                      m_timeouts.secrets_grace.count(), 0,
                                      event::time_handler<&NetworkManager::on_secrets_timeout>,
                                      this);
}

void NetworkManager::on_secrets_timeout() {
    // NEED_AUTH can be brief while NetworkManager loads the stored passphrase.
    // Without a secret agent, a persistent request cannot be answered. Treat it as an
    // authentication failure even though the signal alone cannot identify the cause.
    fail_async(ResultCode::AuthenticationFailed);
}

void NetworkManager::on_timeout() {
    fail_async(ResultCode::Timeout);
}

void NetworkManager::fail_async(ResultCode code) {
    log::message(LOG_NOTICE, "Wi-Fi connection failed: ", to_string(code));

    // Stop reacting to the device and the timers while the profile is deleted.
    m_operation->state_match.reset();
    m_operation->timer.reset();
    m_operation->secrets_timer.reset();
    m_operation->failure = code;

    if (m_operation->profile_path.empty()) {
        report_unresolved();
        return;
    }

    // Deleting the profile also disconnects it. The outcome is reported once it is gone.
    const int result = sd_bus_call_method_async(
        m_bus, m_operation->pending_call.put(), SERVICE.data(), m_operation->profile_path.c_str(),
        PROFILE_INTERFACE.data(), "Delete", event::bus_handler<&NetworkManager::on_profile_deleted>,
        this, "");
    if (result < 0) {
        log::failure("Cannot delete the Wi-Fi profile: ", result);
        report_unresolved();
    }
}

void NetworkManager::on_profile_deleted(sd_bus_message* reply) {
    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        log_error("Cannot delete the Wi-Fi profile: ", error);
        report_unresolved();
        return;
    }

    release_and_report(m_operation->failure);
}

void NetworkManager::report_unresolved() {
    auto unresolved = std::move(m_operation->callbacks.unresolved);
    m_operation.reset();
    unresolved();
}

void NetworkManager::release_and_report(std::optional<ResultCode> failure) {
    auto completion = std::move(m_operation->callbacks.complete);
    m_operation.reset();
    completion(failure);
}

} // namespace hop::daemon::wifi
