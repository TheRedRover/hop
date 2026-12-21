#ifndef HOP_DAEMON_SRC_WIFI_NM_ABI_HPP
#define HOP_DAEMON_SRC_WIFI_NM_ABI_HPP

#include <cstdint>
#include <string_view>

/**
 * The part of the NetworkManager D-Bus API that hopd uses, as defined in libnm's
 * nm-dbus-interface.h. libnm-dev ships the same definitions, but hopd needs only these few.
 * Names follow NetworkManager.
 */
namespace hop::daemon::wifi::nm {

// D-Bus names. sd-bus takes C strings, and these views come from literals, so data() is
// null-terminated.
inline constexpr std::string_view SERVICE = "org.freedesktop.NetworkManager";
inline constexpr std::string_view MANAGER_PATH = "/org/freedesktop/NetworkManager";
inline constexpr std::string_view MANAGER_INTERFACE = "org.freedesktop.NetworkManager";
inline constexpr std::string_view DEVICE_INTERFACE = "org.freedesktop.NetworkManager.Device";
inline constexpr std::string_view SETTINGS_PATH = "/org/freedesktop/NetworkManager/Settings";
inline constexpr std::string_view SETTINGS_INTERFACE = "org.freedesktop.NetworkManager.Settings";
inline constexpr std::string_view PROFILE_INTERFACE =
    "org.freedesktop.NetworkManager.Settings.Connection";

inline constexpr std::uint32_t NM_DEVICE_TYPE_WIFI = 2;

/** Device states in the Device.StateChanged signal. */
inline constexpr std::uint32_t NM_DEVICE_STATE_PREPARE = 40;
inline constexpr std::uint32_t NM_DEVICE_STATE_NEED_AUTH = 60;
inline constexpr std::uint32_t NM_DEVICE_STATE_ACTIVATED = 100;
inline constexpr std::uint32_t NM_DEVICE_STATE_FAILED = 120;

/** Update2() flag that writes the profile to disk. */
inline constexpr std::uint32_t NM_SETTINGS_UPDATE2_FLAG_TO_DISK = 0x1;

/** Reasons in the Device.StateChanged signal for a device that failed. */
inline constexpr std::uint32_t NM_DEVICE_STATE_REASON_IP_CONFIG_UNAVAILABLE = 5;
inline constexpr std::uint32_t NM_DEVICE_STATE_REASON_NO_SECRETS = 7;
inline constexpr std::uint32_t NM_DEVICE_STATE_REASON_SUPPLICANT_DISCONNECT = 8;
inline constexpr std::uint32_t NM_DEVICE_STATE_REASON_SUPPLICANT_TIMEOUT = 11;
inline constexpr std::uint32_t NM_DEVICE_STATE_REASON_DHCP_START_FAILED = 15;
inline constexpr std::uint32_t NM_DEVICE_STATE_REASON_DHCP_ERROR = 16;
inline constexpr std::uint32_t NM_DEVICE_STATE_REASON_DHCP_FAILED = 17;
inline constexpr std::uint32_t NM_DEVICE_STATE_REASON_SSID_NOT_FOUND = 53;
inline constexpr std::uint32_t NM_DEVICE_STATE_REASON_IP_ADDRESS_DUPLICATE = 64;

} // namespace hop::daemon::wifi::nm

#endif // HOP_DAEMON_SRC_WIFI_NM_ABI_HPP
