#include "wifi/network_manager.hpp"
#include "hop/log/log.hpp"
#include "hop/systemd/bus_error.hpp"
#include "hop/systemd/callback.hpp"
#include "wifi/device_lookup.hpp"
#include "wifi/failure_reason.hpp"
#include "wifi/profile_cleanup.hpp"
#include "wifi/profile_settings.hpp"
#include <cerrno>
#include <ctime>
#include <nm-dbus-interface.h>
#include <string_view>
#include <systemd/sd-id128.h>
#include <utility>

namespace hop::daemon::wifi {
namespace {

using hop::provisioning::ResultCode;
using systemd::bus_handler;
using systemd::BusMessage;
using systemd::log_bus_error;
using systemd::time_handler;

/** The standard D-Bus interface for reading properties. */
constexpr const char* PROPERTIES_INTERFACE = "org.freedesktop.DBus.Properties";

/** How late a timer may fire, in microseconds. The default of 250 ms would stretch short limits. */
constexpr std::uint64_t TIMER_ACCURACY_USEC = 1000;

} // namespace

std::unique_ptr<NetworkManager> NetworkManager::create(sd_bus* bus, sd_event* event,
                                                       Timeouts timeouts, int& error) {
    std::string device;
    error = find_wifi_device(bus, device);
    if (error < 0) {
        return nullptr;
    }

    error = delete_stale_profiles(bus);
    if (error < 0) {
        return nullptr;
    }

    return std::unique_ptr<NetworkManager>(
        new NetworkManager(bus, event, std::move(device), timeouts));
}

NetworkManager::NetworkManager(sd_bus* bus, sd_event* event, std::string device, Timeouts timeouts)
    : m_bus(bus), m_event(event), m_device(std::move(device)), m_timeouts(timeouts) {}

bool NetworkManager::connect_async(const hop::wifi::WifiCredentials& credentials,
                                   Callbacks callbacks) {
    if (m_attempt.has_value()) {
        return false; // Another attempt is in progress.
    }

    // NetworkManager refuses a second profile with the same UUID, and a profile left by a crashed
    // run may still exist, so every attempt gets a fresh one.
    sd_id128_t uuid{};
    int result = sd_id128_randomize(&uuid);
    if (result < 0) {
        log::failure("Cannot create a profile UUID: ", result);
        return false;
    }

    // The call carries the passphrase. It is marked sensitive, so its buffer is wiped on release.
    BusMessage call;
    result = sd_bus_message_new_method_call(m_bus, call.reset_and_get_address(), NM_DBUS_SERVICE,
                                            NM_DBUS_PATH, NM_DBUS_INTERFACE,
                                            "AddAndActivateConnection2");
    if (result >= 0) {
        result = append_profile_settings(call.get(), credentials, uuid);
    }

    // "/" lets NetworkManager choose the access point. The profile stays in memory until saved.
    if (result >= 0) {
        result = sd_bus_message_append(call.get(), "ooa{sv}", m_device.c_str(), "/", 1, "persist",
                                       "s", "memory");
    }

    if (result < 0) {
        log::failure("Cannot build the Wi-Fi request: ", result);
        return false;
    }

    m_attempt.emplace();

    // Subscribe before activating, so no state change of this attempt can slip past.
    result = sd_bus_match_signal_async(
        m_bus, m_attempt->device_state_subscription.reset_and_get_address(), NM_DBUS_SERVICE,
        m_device.c_str(), NM_DBUS_INTERFACE_DEVICE, "StateChanged",
        bus_handler<&NetworkManager::on_device_state>, nullptr, this);

    if (result >= 0) {
        result =
            sd_bus_call_async(m_bus, m_attempt->pending_call.reset_and_get_address(), call.get(),
                              bus_handler<&NetworkManager::on_activation_started>, this, 0);
    }

    if (result >= 0) {
        result = sd_event_add_time_relative(m_event, m_attempt->timer.reset_and_get_address(),
                                            CLOCK_MONOTONIC, m_timeouts.connection.count(),
                                            TIMER_ACCURACY_USEC,
                                            time_handler<&NetworkManager::on_timeout>, this);
    }

    if (result < 0) {
        log::failure("Cannot send the Wi-Fi request: ", result);
        m_attempt.reset();
        return false;
    }

    m_attempt->callbacks = std::move(callbacks);
    return true;
}

void NetworkManager::on_activation_started(sd_bus_message* reply) {
    m_attempt->pending_call.reset();

    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        log_bus_error("NetworkManager refused the Wi-Fi connection: ", error);

        // Without a reply, NetworkManager may still have created the profile.
        if (sd_bus_error_has_names(error, SD_BUS_ERROR_NO_REPLY, SD_BUS_ERROR_DISCONNECTED)) {
            report_unresolved();
            return;
        }

        report(ResultCode::ConnectionFailed);
        return;
    }

    const char* profile_path    = nullptr;
    const char* activation_path = nullptr;
    const int result            = sd_bus_message_read(reply, "oo", &profile_path, &activation_path);
    if (result <= 0 || std::string_view(profile_path) == "/" ||
        std::string_view(activation_path) == "/") {
        log::failure("Cannot read the Wi-Fi activation paths: ", result < 0 ? result : -EBADMSG);
        report_unresolved();
        return;
    }

    m_attempt->profile_path    = profile_path;
    m_attempt->activation_path = activation_path;
    log::message(LOG_DEBUG, "Wi-Fi profile: ", m_attempt->profile_path);
}

void NetworkManager::on_device_state(sd_bus_message* signal) {
    std::uint32_t state    = 0;
    std::uint32_t previous = 0;
    std::uint32_t reason   = 0;
    if (sd_bus_message_read(signal, "uuu", &state, &previous, &reason) < 0) {
        return;
    }

    log::message(LOG_DEBUG, "Wi-Fi device state: ",
                 std::to_string(previous) + " -> " + std::to_string(state) + ", reason " +
                     std::to_string(reason));

    // Until AddAndActivateConnection2 replies, the signals may belong to an earlier connection.
    if (m_attempt->activation_path.empty()) {
        return;
    }

    // The active connection check is in flight. Any state but ACTIVATED makes its answer stale,
    // even if the device reconnects right away.
    if (m_attempt->pending_call) {
        if (state != NM_DEVICE_STATE_ACTIVATED) {
            fail_async(ResultCode::Interrupted);
        }

        return;
    }

    // Each NEED_AUTH starts a fresh grace period, and any other state cancels it.
    m_attempt->secrets_timer.reset();

    switch (state) {
        case NM_DEVICE_STATE_ACTIVATED:
            check_active_connection_async();
            return;

        case NM_DEVICE_STATE_NEED_AUTH: {
            // A rejected passphrase does not fail the device. NetworkManager waits here for new
            // secrets, and hopd runs no secret agent to give them. NEED_AUTH also passes briefly
            // while the stored passphrase loads, so only a lasting one counts as a rejection.
            const int result = sd_event_add_time_relative(
                m_event, m_attempt->secrets_timer.reset_and_get_address(), CLOCK_MONOTONIC,
                m_timeouts.secrets_grace.count(), TIMER_ACCURACY_USEC,
                time_handler<&NetworkManager::on_secrets_timeout>, this);
            if (result < 0) {
                log::failure("Cannot start the password timer: ", result);
                fail_async(ResultCode::AuthenticationFailed);
            }

            return;
        }

        case NM_DEVICE_STATE_FAILED:
            fail_async(result_for_device_failure(reason));
            return;

        default:
            return;
    }
}

void NetworkManager::check_active_connection_async() {
    const int result = sd_bus_call_method_async(
        m_bus, m_attempt->pending_call.reset_and_get_address(), NM_DBUS_SERVICE, m_device.c_str(),
        PROPERTIES_INTERFACE, "Get", bus_handler<&NetworkManager::on_active_connection>, this, "ss",
        NM_DBUS_INTERFACE_DEVICE, "ActiveConnection");

    if (result < 0) {
        log::failure("Cannot request the active connection: ", result);
        fail_async(ResultCode::Interrupted);
    }
}

void NetworkManager::on_active_connection(sd_bus_message* reply) {
    m_attempt->pending_call.reset();

    const char* path = nullptr;
    const int result = sd_bus_message_read(reply, "v", "o", &path);
    if (result <= 0) {
        log::failure("Cannot read the active connection: ", result < 0 ? result : -EBADMSG);
        fail_async(ResultCode::Interrupted);
        return;
    }

    // ACTIVATED may come from another profile that the device switched to meanwhile. Ours
    // requires IPv4, so when the device runs it, it also has an address.
    if (m_attempt->activation_path != path) {
        fail_async(ResultCode::Interrupted);
        return;
    }

    save_profile_async();
}

void NetworkManager::save_profile_async() {
    // The connection works. Later state changes must not undo the save.
    m_attempt->device_state_subscription.reset();

    const int result = sd_bus_call_method_async(
        m_bus, m_attempt->pending_call.reset_and_get_address(), NM_DBUS_SERVICE,
        m_attempt->profile_path.c_str(), NM_DBUS_INTERFACE_SETTINGS_CONNECTION, "Update2",
        bus_handler<&NetworkManager::on_profile_saved>, this, "a{sa{sv}}ua{sv}", 0,
        static_cast<std::uint32_t>(NM_SETTINGS_UPDATE2_FLAG_TO_DISK), 0);
    if (result < 0) {
        log::failure("Cannot save the Wi-Fi profile: ", result);
        fail_async(ResultCode::ConnectionFailed);
    }
}

void NetworkManager::on_profile_saved(sd_bus_message* reply) {
    m_attempt->pending_call.reset();

    // A working connection still fails setup if the profile cannot survive a reboot.
    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        log_bus_error("Cannot save the Wi-Fi profile: ", error);
        fail_async(ResultCode::ConnectionFailed);
        return;
    }

    log::message(LOG_INFO, "Connected to Wi-Fi");
    report(std::nullopt);
}

void NetworkManager::on_secrets_timeout() {
    // NEED_AUTH outlasted the grace period, so the access point rejected the passphrase.
    fail_async(ResultCode::AuthenticationFailed);
}

void NetworkManager::on_timeout() {
    fail_async(ResultCode::Timeout);
}

void NetworkManager::fail_async(ResultCode code) {
    log::message(LOG_NOTICE, "Wi-Fi connection failed: ", hop::provisioning::to_string(code));

    // Stop following the device and the timers while the profile is deleted.
    m_attempt->device_state_subscription.reset();
    m_attempt->timer.reset();
    m_attempt->secrets_timer.reset();
    m_attempt->failure = code;

    // The activation request is still in flight, so nobody knows whether a profile exists.
    if (m_attempt->profile_path.empty()) {
        report_unresolved();
        return;
    }

    // Deleting the profile also disconnects it. The failure is reported once it is gone.
    const int result = sd_bus_call_method_async(
        m_bus, m_attempt->pending_call.reset_and_get_address(), NM_DBUS_SERVICE,
        m_attempt->profile_path.c_str(), NM_DBUS_INTERFACE_SETTINGS_CONNECTION, "Delete",
        bus_handler<&NetworkManager::on_profile_deleted>, this, "");
    if (result < 0) {
        log::failure("Cannot delete the Wi-Fi profile: ", result);
        report_unresolved();
    }
}

void NetworkManager::on_profile_deleted(sd_bus_message* reply) {
    if (const sd_bus_error* error = sd_bus_message_get_error(reply)) {
        log_bus_error("Cannot delete the Wi-Fi profile: ", error);
        report_unresolved();
        return;
    }

    report(m_attempt->failure);
}

void NetworkManager::report_unresolved() {
    // Release the attempt first: the callback may start the next one.
    auto unresolved = std::move(m_attempt->callbacks.unresolved);
    m_attempt.reset();
    unresolved();
}

void NetworkManager::report(std::optional<ResultCode> failure) {
    // Release the attempt first: the callback may start the next one.
    auto complete = std::move(m_attempt->callbacks.complete);
    m_attempt.reset();
    complete(failure);
}

} // namespace hop::daemon::wifi
