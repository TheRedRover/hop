#include "wifi/network_manager.hpp"
#include "event/callback.hpp"
#include "hop/log/log.hpp"
#include "wifi/failure_reason.hpp"
#include "wifi/nm_abi.hpp"
#include "wifi/profile_settings.hpp"
#include <array>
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
inline constexpr std::string_view ACTIVE_INTERFACE =
    "org.freedesktop.NetworkManager.Connection.Active";
inline constexpr std::string_view SETTINGS_PATH = "/org/freedesktop/NetworkManager/Settings";
inline constexpr std::string_view SETTINGS_INTERFACE = "org.freedesktop.NetworkManager.Settings";
inline constexpr std::string_view PROFILE_INTERFACE =
    "org.freedesktop.NetworkManager.Settings.Connection";
inline constexpr std::string_view INVALID_CONNECTION_ERROR =
    "org.freedesktop.NetworkManager.Settings.InvalidConnection";

/** Read an object path property, blocking. */
int get_path_property(sd_bus* bus, const std::string& path, std::string_view interface,
                      const char* name, std::string& value) {
    sd_bus_message* reply = nullptr;
    int result = sd_bus_get_property(bus, SERVICE.data(), path.c_str(), interface.data(), name,
                                     nullptr, &reply, "o");
    if (result < 0) {
        return result;
    }

    const char* text = nullptr;
    result = sd_bus_message_read(reply, "o", &text);
    if (result >= 0) {
        value = text;
    }

    sd_bus_message_unref(reply);
    return result;
}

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

bool NetworkManager::start_async(ActivationId activation, hop::wifi::WifiCredentials credentials,
                                 Callbacks callbacks) {
    if (m_operation) {
        return false;
    }
    m_operation.emplace().phase = Phase::Activating;
    sd_bus_message* call = nullptr;
    int result =
        sd_bus_message_new_method_call(m_bus, &call, SERVICE.data(), MANAGER_PATH.data(),
                                       MANAGER_INTERFACE.data(), "AddAndActivateConnection2");
    if (result >= 0) {
        result = append_profile_settings(call, credentials, activation.profile_uuid);
    }

    // "/" lets NetworkManager choose the access point. The profile stays in memory until it works.
    if (result >= 0) {
        result = sd_bus_message_append(call, "ooa{sv}", m_device.c_str(), "/", 1, "persist", "s",
                                       "memory");
    }

    // Subscribe before the request: the bus delivers both in order, so no state change is missed.
    if (result >= 0) {
        result = sd_bus_match_signal_async(
            m_bus, m_operation->state_match.put(), SERVICE.data(), m_device.c_str(),
            DEVICE_INTERFACE.data(), "StateChanged",
            event::bus_handler<&NetworkManager::on_device_state>, nullptr, this);
    }

    if (result >= 0) {
        result =
            sd_bus_call_async(m_bus, m_operation->call.put(), call,
                              event::bus_handler<&NetworkManager::on_activation_started>, this, 0);
    }

    if (result >= 0) {
        result = sd_event_add_time_relative(m_event, m_operation->timer.put(), CLOCK_MONOTONIC,
                                            m_timeouts.connection.count(), 0,
                                            event::time_handler<&NetworkManager::on_timeout>, this);
    }

    // The message is marked sensitive, so freeing it erases the passphrase.
    sd_bus_message_unref(call);

    if (result < 0) {
        log::failure("Cannot request the Wi-Fi connection: ", result);
        m_operation.reset();
        return false;
    }

    m_operation->callbacks = std::move(callbacks);
    return true;
}

bool NetworkManager::find_outcome_async(ActivationId activation, Callbacks callbacks,
                                        std::optional<ResultCode> cleanup) {
    if (m_operation) {
        return false;
    }
    m_operation.emplace().phase = Phase::Recovering;
    std::array<char, 37> uuid{};
    uuid_unparse_lower(activation.profile_uuid.data(), uuid.data());

    const int result = sd_bus_call_method_async(
        m_bus, m_operation->call.put(), SERVICE.data(), SETTINGS_PATH.data(),
        SETTINGS_INTERFACE.data(), "GetConnectionByUuid",
        event::bus_handler<&NetworkManager::on_profile_found>, this, "s", uuid.data());
    if (result < 0) {
        log::failure("Cannot look up the Wi-Fi profile: ", result);
        m_operation.reset();
        return false;
    }

    m_operation->callbacks = std::move(callbacks);
    m_operation->cleanup = cleanup;
    return true;
}

void NetworkManager::on_profile_found(sd_bus_message* reply) {
    m_operation->call.reset();

    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        if (sd_bus_error_has_name(error, INVALID_CONNECTION_ERROR.data())) {
            // A profile kept in memory does not survive a reboot.
            log::message(LOG_INFO, "The interrupted Wi-Fi profile is gone");
            release_and_report(m_operation->cleanup.value_or(ResultCode::Interrupted));
            return;
        }

        log_error("Cannot look up the Wi-Fi profile: ", error);
        report_unresolved();
        return;
    }

    check_device(reply);
}

void NetworkManager::check_device(sd_bus_message* reply) {
    const char* profile = nullptr;
    int result = sd_bus_message_read(reply, "o", &profile);
    if (result < 0) {
        log::failure("Cannot read the Wi-Fi profile path: ", result);
        report_unresolved();
        return;
    }

    m_operation->profile = profile;
    if (m_operation->cleanup) {
        fail_async(*m_operation->cleanup);
        return;
    }

    // The reads below block, which is acceptable once at startup and keeps the logic linear.
    // Subscribe before reading the state, so no later change is missed.
    result = sd_bus_match_signal(m_bus, m_operation->state_match.put(), SERVICE.data(),
                                 m_device.c_str(), DEVICE_INTERFACE.data(), "StateChanged",
                                 event::bus_handler<&NetworkManager::on_device_state>, this);

    std::uint32_t state = 0;
    if (result >= 0) {
        result =
            sd_bus_get_property_trivial(m_bus, SERVICE.data(), m_device.c_str(),
                                        DEVICE_INTERFACE.data(), "State", nullptr, 'u', &state);
    }

    std::string active;
    if (result >= 0) {
        result = get_path_property(m_bus, m_device, DEVICE_INTERFACE, "ActiveConnection", active);
    }

    std::string active_profile;
    if (result >= 0 && active != "/") {
        result = get_path_property(m_bus, active, ACTIVE_INTERFACE, "Connection", active_profile);
    }

    if (result < 0) {
        log::failure("Cannot read the Wi-Fi device state: ", result);
        report_unresolved();
        return;
    }

    m_operation->phase = Phase::Connecting;

    const bool connecting =
        state >= nm::NM_DEVICE_STATE_PREPARE && state < nm::NM_DEVICE_STATE_ACTIVATED;

    if (active_profile != m_operation->profile) {
        log::message(LOG_INFO, "The interrupted Wi-Fi connection is not active");
        fail_async(ResultCode::Interrupted);
    } else if (state == nm::NM_DEVICE_STATE_ACTIVATED) {
        save_profile_async();
    } else if (!connecting) {
        fail_async(ResultCode::Interrupted);
    } else {
        // Still connecting: wait for the outcome as start_async() does.
        log::message(LOG_INFO, "Waiting for the interrupted Wi-Fi connection");
        result = sd_event_add_time_relative(m_event, m_operation->timer.put(), CLOCK_MONOTONIC,
                                            m_timeouts.connection.count(), 0,
                                            event::time_handler<&NetworkManager::on_timeout>, this);
        if (result >= 0 && state == nm::NM_DEVICE_STATE_NEED_AUTH) {
            result = start_secrets_timer();
        }

        if (result < 0) {
            log::failure("Cannot start the Wi-Fi timer: ", result);
            fail_async(ResultCode::Interrupted);
        }
    }
}

void NetworkManager::report_unresolved() {
    auto unresolved = std::move(m_operation->callbacks.unresolved);
    m_operation.reset();
    unresolved();
}

void NetworkManager::on_activation_started(sd_bus_message* reply) {
    m_operation->call.reset();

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

    const char* profile = nullptr;
    const int result = sd_bus_message_read(reply, "o", &profile);
    if (result < 0) {
        log::failure("Cannot read the Wi-Fi profile path: ", result);
        report_unresolved();
        return;
    }

    m_operation->profile = profile;
    m_operation->phase = Phase::Connecting;
    log::message(LOG_DEBUG, "Wi-Fi profile: ", m_operation->profile);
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

    // NetworkManager replies to the request before the device changes state. If a change still
    // came first, it is ignored and the timeout reports the attempt.
    if (m_operation->phase != Phase::Connecting) {
        return;
    }

    // Any change ends a request for secrets; a new one starts its own grace period.
    m_operation->secrets_timer.reset();

    if (state == nm::NM_DEVICE_STATE_ACTIVATED) {
        save_profile_async();
    } else if (state == nm::NM_DEVICE_STATE_NEED_AUTH) {
        const int result = start_secrets_timer();
        if (result < 0) {
            log::failure("Cannot start the Wi-Fi timer: ", result);
            fail_async(ResultCode::AuthenticationFailed);
        }
    } else if (state == nm::NM_DEVICE_STATE_FAILED) {
        fail_async(result_for_device_failure(reason));
    }
}

void NetworkManager::save_profile_async() {
    m_operation->phase = Phase::Saving;
    m_operation->state_match.reset();

    const int result = sd_bus_call_method_async(
        m_bus, m_operation->call.put(), SERVICE.data(), m_operation->profile.c_str(),
        PROFILE_INTERFACE.data(), "Update2", event::bus_handler<&NetworkManager::on_saved>, this,
        "a{sa{sv}}ua{sv}", 0, nm::NM_SETTINGS_UPDATE2_FLAG_TO_DISK, 0);
    if (result < 0) {
        log::failure("Cannot save the Wi-Fi profile: ", result);
        fail_async(ResultCode::AssociationFailed);
    }
}

void NetworkManager::on_saved(sd_bus_message* reply) {
    m_operation->call.reset();

    // No result code describes a profile that works but cannot be kept; the configurator can
    // retry.
    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        log_error("Cannot save the Wi-Fi profile: ", error);
        fail_async(ResultCode::AssociationFailed);
        return;
    }

    log::message(LOG_INFO, "Connected to Wi-Fi");
    release_and_report(std::nullopt);
}

int NetworkManager::start_secrets_timer() {
    return sd_event_add_time_relative(m_event, m_operation->secrets_timer.put(), CLOCK_MONOTONIC,
                                      m_timeouts.secrets_grace.count(), 0,
                                      event::time_handler<&NetworkManager::on_secrets_timeout>,
                                      this);
}

void NetworkManager::on_secrets_timeout() {
    m_operation->secrets_timer.reset();

    // NetworkManager asks for the stored passphrase at the start of every connection and gets
    // it at once. A request that lasts means the access point rejected it, and without a secret
    // agent NetworkManager would wait indefinitely. A missing access point fails with
    // SSID_NOT_FOUND instead; only a handshake that times out on a weak signal ends up here too.
    fail_async(ResultCode::AuthenticationFailed);
}

void NetworkManager::on_timeout() {
    m_operation->timer.reset();
    fail_async(ResultCode::Timeout);
}

void NetworkManager::fail_async(ResultCode code) {
    log::message(LOG_NOTICE, "Wi-Fi connection failed: ", to_string(code));

    // Stop reacting to the device and the timers while the profile is deleted.
    m_operation->state_match.reset();
    m_operation->timer.reset();
    m_operation->secrets_timer.reset();
    m_operation->phase = Phase::Deleting;

    if (!m_operation->cleanup && m_operation->callbacks.cleanup_started) {
        m_operation->callbacks.cleanup_started(code);
    }

    m_operation->cleanup = code;

    if (m_operation->profile.empty()) {
        report_unresolved();
        return;
    }

    // Deleting the profile also disconnects it. The outcome is reported once it is gone.
    m_operation->call.reset();
    const int result =
        sd_bus_call_method_async(m_bus, m_operation->call.put(), SERVICE.data(),
                                 m_operation->profile.c_str(), PROFILE_INTERFACE.data(), "Delete",
                                 event::bus_handler<&NetworkManager::on_deleted>, this, "");
    if (result < 0) {
        log::failure("Cannot delete the Wi-Fi profile: ", result);
        report_unresolved();
    }
}

void NetworkManager::on_deleted(sd_bus_message* reply) {
    m_operation->call.reset();

    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        log_error("Cannot delete the Wi-Fi profile: ", error);
        report_unresolved();
        return;
    }

    release_and_report(m_operation->cleanup);
}

void NetworkManager::release_and_report(std::optional<ResultCode> failure) {
    auto completion = std::move(m_operation->callbacks.complete);
    m_operation.reset();
    completion(failure);
}

} // namespace hop::daemon::wifi
