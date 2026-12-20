#include "wifi/network_manager.hpp"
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
#include <vector>

namespace hop::daemon::wifi {
namespace {

using hop::provisioning::ResultCode;

// sd-bus takes C strings. These views come from literals, so data() is null-terminated.
inline constexpr std::string_view SERVICE = "org.freedesktop.NetworkManager";
inline constexpr std::string_view MANAGER_PATH = "/org/freedesktop/NetworkManager";
inline constexpr std::string_view MANAGER_INTERFACE = "org.freedesktop.NetworkManager";
inline constexpr std::string_view DEVICE_INTERFACE = "org.freedesktop.NetworkManager.Device";
inline constexpr std::string_view PROFILE_INTERFACE =
    "org.freedesktop.NetworkManager.Settings.Connection";

/** Longest wait from the request to an activated device with an address. */
inline constexpr std::uint64_t CONNECTION_TIMEOUT_USEC = 60ULL * 1000 * 1000;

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

std::unique_ptr<NetworkManager> NetworkManager::create(sd_bus* bus, sd_event* event, int& error) {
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

    // With several Wi-Fi devices the lowest path wins, so the choice does not depend on order.
    std::string device;
    for (const std::string& path : paths) {
        std::uint32_t type = 0;
        const int result =
            sd_bus_get_property_trivial(bus, SERVICE.data(), path.c_str(), DEVICE_INTERFACE.data(),
                                        "DeviceType", &bus_error, 'u', &type);
        sd_bus_error_free(&bus_error);

        if (result >= 0 && type == nm::NM_DEVICE_TYPE_WIFI && (device.empty() || device > path)) {
            device = path;
        }
    }

    if (device.empty()) {
        error = -ENODEV;
        return nullptr;
    }

    log::message(LOG_DEBUG, "Wi-Fi device: ", device);
    return std::unique_ptr<NetworkManager>(new NetworkManager(bus, event, std::move(device)));
}

NetworkManager::NetworkManager(sd_bus* bus, sd_event* event, std::string device)
    : m_bus(bus), m_event(event), m_device(std::move(device)) {}

NetworkManager::~NetworkManager() {
    sd_bus_slot_unref(m_call);
    sd_bus_slot_unref(m_state_match);
    sd_event_source_disable_unref(m_timer);
    sd_event_source_disable_unref(m_deferred);
}

bool NetworkManager::start(ActivationId activation, hop::wifi::WifiCredentials credentials,
                           Completion completion) {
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
        result = sd_bus_match_signal_async(m_bus, &m_state_match, SERVICE.data(), m_device.c_str(),
                                           DEVICE_INTERFACE.data(), "StateChanged", on_device_state,
                                           nullptr, this);
    }

    if (result >= 0) {
        result = sd_bus_call_async(m_bus, &m_call, call, on_activation_started, this, 0);
    }

    if (result >= 0) {
        result = sd_event_add_time_relative(m_event, &m_timer, CLOCK_MONOTONIC,
                                            CONNECTION_TIMEOUT_USEC, 0, on_timeout, this);
    }

    // The message is marked sensitive, so freeing it erases the passphrase.
    sd_bus_message_unref(call);

    if (result < 0) {
        log::failure("Cannot request the Wi-Fi connection: ", result);
        m_call = sd_bus_slot_unref(m_call);
        m_state_match = sd_bus_slot_unref(m_state_match);
        m_timer = sd_event_source_disable_unref(m_timer);
        return false;
    }

    m_completion = std::move(completion);
    m_profile.clear();
    m_secret_requests = 0;
    return true;
}

void NetworkManager::find_outcome(ActivationId, Completion completion) {
    // Without a lookup by UUID, every interrupted connection is reported as Interrupted.
    m_completion = std::move(completion);
    const int result = sd_event_add_defer(m_event, &m_deferred, on_deferred, this);
    if (result < 0) {
        log::failure("Cannot schedule the Wi-Fi outcome: ", result);
    }
}

int NetworkManager::on_activation_started(sd_bus_message* reply, void* userdata, sd_bus_error*) {
    auto* manager = static_cast<NetworkManager*>(userdata);
    manager->m_call = sd_bus_slot_unref(manager->m_call);

    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        log_error("NetworkManager rejected the Wi-Fi connection: ", error);
        manager->release_and_report(ResultCode::AssociationFailed);
        return 0;
    }

    const char* profile = nullptr;
    const int result = sd_bus_message_read(reply, "o", &profile);
    if (result < 0) {
        log::failure("Cannot read the Wi-Fi profile path: ", result);
        manager->release_and_report(ResultCode::AssociationFailed);
        return 0;
    }

    manager->m_profile = profile;
    log::message(LOG_DEBUG, "Wi-Fi profile: ", manager->m_profile);
    return 0;
}

int NetworkManager::on_device_state(sd_bus_message* signal, void* userdata, sd_bus_error*) {
    auto* manager = static_cast<NetworkManager*>(userdata);

    std::uint32_t state = 0;
    std::uint32_t previous = 0;
    std::uint32_t reason = 0;
    if (sd_bus_message_read(signal, "uuu", &state, &previous, &reason) < 0) {
        return 0;
    }

    log::message(LOG_DEBUG, "Wi-Fi device state: ",
                 std::to_string(previous) + " -> " + std::to_string(state) + ", reason " +
                     std::to_string(reason));

    // NetworkManager replies to the request before the device changes state. If a change still
    // came first, it is ignored and the timeout reports the attempt.
    if (manager->m_profile.empty()) {
        return 0;
    }

    if (state == nm::NM_DEVICE_STATE_ACTIVATED) {
        manager->save_profile();
    } else if (state == nm::NM_DEVICE_STATE_NEED_AUTH && ++manager->m_secret_requests > 1) {
        // The first request loads the passphrase stored in the profile. NetworkManager asks
        // again after the access point rejected it, and without a secret agent it would wait
        // indefinitely. A missing access point fails with SSID_NOT_FOUND instead; only a
        // handshake that times out on a weak signal is misreported here.
        manager->fail(ResultCode::AuthenticationFailed);
    } else if (state == nm::NM_DEVICE_STATE_FAILED) {
        manager->fail(result_for_device_failure(reason));
    }

    return 0;
}

void NetworkManager::save_profile() {
    // Stop watching: the device is activated, only the write remains.
    m_state_match = sd_bus_slot_unref(m_state_match);

    const int result = sd_bus_call_method_async(
        m_bus, &m_call, SERVICE.data(), m_profile.c_str(), PROFILE_INTERFACE.data(), "Update2",
        on_saved, this, "a{sa{sv}}ua{sv}", 0, nm::NM_SETTINGS_UPDATE2_FLAG_TO_DISK, 0);
    if (result < 0) {
        log::failure("Cannot save the Wi-Fi profile: ", result);
        fail(ResultCode::AssociationFailed);
    }
}

int NetworkManager::on_saved(sd_bus_message* reply, void* userdata, sd_bus_error*) {
    auto* manager = static_cast<NetworkManager*>(userdata);
    manager->m_call = sd_bus_slot_unref(manager->m_call);

    // No result code describes a profile that works but cannot be kept; the configurator can
    // retry.
    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        log_error("Cannot save the Wi-Fi profile: ", error);
        manager->fail(ResultCode::AssociationFailed);
        return 0;
    }

    log::message(LOG_INFO, "Connected to Wi-Fi");
    manager->release_and_report(std::nullopt);
    return 0;
}

int NetworkManager::on_timeout(sd_event_source*, std::uint64_t, void* userdata) {
    auto* manager = static_cast<NetworkManager*>(userdata);
    manager->m_timer = sd_event_source_disable_unref(manager->m_timer);
    manager->fail(ResultCode::Timeout);
    return 0;
}

int NetworkManager::on_deferred(sd_event_source*, void* userdata) {
    auto* manager = static_cast<NetworkManager*>(userdata);
    manager->m_deferred = sd_event_source_disable_unref(manager->m_deferred);
    manager->release_and_report(ResultCode::Interrupted);
    return 0;
}

void NetworkManager::fail(ResultCode code) {
    log::message(LOG_NOTICE, "Wi-Fi connection failed: ", to_string(code));

    // Stop reacting to the device and the timer while the profile is deleted.
    m_state_match = sd_bus_slot_unref(m_state_match);
    m_timer = sd_event_source_disable_unref(m_timer);
    m_failure = code;

    if (m_profile.empty()) {
        release_and_report(code);
        return;
    }

    // Deleting the profile also disconnects it. The outcome is reported once it is gone.
    m_call = sd_bus_slot_unref(m_call);
    const int result =
        sd_bus_call_method_async(m_bus, &m_call, SERVICE.data(), m_profile.c_str(),
                                 PROFILE_INTERFACE.data(), "Delete", on_deleted, this, "");
    if (result < 0) {
        log::failure("Cannot delete the Wi-Fi profile: ", result);
        release_and_report(code);
    }
}

int NetworkManager::on_deleted(sd_bus_message* reply, void* userdata, sd_bus_error*) {
    auto* manager = static_cast<NetworkManager*>(userdata);
    manager->m_call = sd_bus_slot_unref(manager->m_call);

    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        log_error("Cannot delete the Wi-Fi profile: ", error);
    }

    manager->release_and_report(manager->m_failure);
    return 0;
}

void NetworkManager::release_and_report(std::optional<ResultCode> failure) {
    m_call = sd_bus_slot_unref(m_call);
    m_state_match = sd_bus_slot_unref(m_state_match);
    m_timer = sd_event_source_disable_unref(m_timer);
    m_profile.clear();

    // The completion may start the next connection, so the state is cleared first.
    if (auto completion = std::exchange(m_completion, nullptr)) {
        completion(failure);
    }
}

} // namespace hop::daemon::wifi
