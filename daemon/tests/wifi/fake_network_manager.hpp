#ifndef HOP_DAEMON_TESTS_WIFI_FAKE_NETWORK_MANAGER_HPP
#define HOP_DAEMON_TESTS_WIFI_FAKE_NETWORK_MANAGER_HPP

#include "hop/systemd/handle.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <future>
#include <string>
#include <string_view>
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>
#include <thread>
#include <vector>

namespace hop::daemon::wifi::fake {

// The objects that the fake creates for every activation.
inline constexpr std::string_view PROFILE_PATH = "/org/freedesktop/NetworkManager/Settings/7";
inline constexpr std::string_view ACTIVATION_PATH =
    "/org/freedesktop/NetworkManager/ActiveConnection/5";

/** A network device as the fake NetworkManager reports it. */
struct FakeDevice {
    std::string path;          ///< Object path.
    std::uint32_t type = 0;    ///< NetworkManager device type, such as NM_DEVICE_TYPE_WIFI.
    bool type_readable = true; ///< False makes reading DeviceType fail with AccessDenied.
};

/** A profile that the fake NetworkManager already has, as ListConnections lists it. */
struct FakeProfile {
    std::string path;      ///< Object path.
    bool saved = true;     ///< False sets the UNSAVED flag.
    std::string owner;     ///< Value of the hopd owner key in user data, empty for no user data.
    bool readable  = true; ///< False makes reading its flags fail with AccessDenied.
    bool deletable = true; ///< False makes Delete fail with AccessDenied.
};

/** One StateChanged signal of the activated device. */
struct StateChange {
    std::uint32_t state  = 0;          ///< The new device state.
    std::uint32_t reason = 0;          ///< Why the state changed.
    std::chrono::milliseconds after{}; ///< Delay after the activation reply.
};

/**
 * Serves the part of NetworkManager's D-Bus API that hopd uses, over a private socket pair.
 *
 * It answers from its own thread, because hopd blocks on some calls. Configure it before
 * start(). Read the atomic records at any time and the others after stop().
 */
class FakeNetworkManager {
  public:
    // Configuration.
    std::vector<FakeDevice> devices;                  ///< Listed by GetDevices, in order.
    std::vector<FakeProfile> profiles;                ///< Listed by ListConnections, in order.
    std::vector<StateChange> states_after_activation; ///< Signals after each activation.
    std::string active_connection{ACTIVATION_PATH};   ///< What ActiveConnection reads.
    bool refuse_list_profiles     = false;            ///< ListConnections fails.
    bool refuse_activation        = false;            ///< AddAndActivateConnection2 fails.
    bool refuse_active_connection = false;            ///< Reading ActiveConnection fails.
    bool refuse_save              = false;            ///< Update2 cannot persist the candidate.
    bool lose_activation_reply    = false; ///< Profile exists, but the caller gets NoReply.
    bool missing_activation_path  = false; ///< The reply has no usable activation path.
    bool refuse_delete            = false; ///< Delete fails.
    bool disconnect_during_check  = false; ///< DISCONNECTED arrives before ActiveConnection.

    // Records.
    std::vector<std::string> deleted_profiles; ///< Listed profiles that Delete removed.
    std::vector<std::string> profile_uuids;    ///< The UUID of every activation request.
    std::string activated_device;              ///< The device of the last activation.
    std::string persist;                       ///< The persist option of the last activation.
    int active_connection_reads       = 0;     ///< How often ActiveConnection was read.
    bool profile_exists               = false; ///< An activated profile was not deleted.
    std::atomic<bool> profile_saved   = false; ///< Update2 asked to write to disk.
    std::atomic<bool> profile_deleted = false; ///< Delete succeeded.

    FakeNetworkManager() = default;

    FakeNetworkManager(const FakeNetworkManager&)            = delete;
    FakeNetworkManager& operator=(const FakeNetworkManager&) = delete;

    /** Stop serving before the client bus closes. */
    ~FakeNetworkManager();

    /** Start serving on a thread and connect the client bus. Return false if setup fails. */
    [[nodiscard]]
    bool start();

    /** Stop serving and join the thread. Calling it again does nothing. */
    void stop();

    /** The client end, as hopd would use the system bus. */
    [[nodiscard]]
    sd_bus* bus() const noexcept {
        return m_client.get();
    }

  private:
    /** A delayed signal and what it needs when its timer fires. */
    struct Scheduled {
        FakeNetworkManager* fake; ///< The fake that emits it.
        std::string device;       ///< The device it belongs to.
        StateChange change;       ///< The signal itself.
    };

    /** Set up the server bus and run its loop until stop(). Runs on the thread. */
    void serve(int fd, std::promise<int>& ready);

    /** Answer one method call. */
    static int on_call(sd_bus_message* call, void* userdata, sd_bus_error* error);

    /** Emit a scheduled signal. */
    static int on_scheduled(sd_event_source* source, std::uint64_t usec, void* userdata);

    /** Reply to GetDevices with the device paths. */
    int list_devices(sd_bus_message* call) const;

    /** Reply to ListConnections with the profile paths. */
    int list_profiles(sd_bus_message* call) const;

    /** Reply to Properties.Get for DeviceType, ActiveConnection or a profile's Flags. */
    int read_property(sd_bus_message* call, std::string_view path);

    /** Reply to GetSettings with the connection id and the user data of a listed profile. */
    int read_settings(sd_bus_message* call, std::string_view path) const;

    /** Delete a listed profile, unless it refuses. */
    int delete_profile(sd_bus_message* call, std::string_view path);

    /** Record the request, reply with the profile and activation, then emit the states. */
    int activate(sd_bus_message* call);

    /** Emit StateChanged for the device. */
    void emit_state(const std::string& device, const StateChange& change);

    // The thread's own server objects, valid while it serves.
    sd_bus* m_server = nullptr;
    sd_event* m_loop = nullptr;
    std::deque<Scheduled> m_scheduled;

    // The peer never authenticates once the fake stops, so closing must not wait to flush.
    systemd::Handle<sd_bus*, sd_bus_close_unref> m_client;
    std::thread m_thread;
    int m_stop_fd = -1;
};

} // namespace hop::daemon::wifi::fake

#endif // HOP_DAEMON_TESTS_WIFI_FAKE_NETWORK_MANAGER_HPP
