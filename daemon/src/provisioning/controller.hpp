#ifndef HOP_DAEMON_SRC_PROVISIONING_CONTROLLER_HPP
#define HOP_DAEMON_SRC_PROVISIONING_CONTROLLER_HPP

#include "provisioning/machine.hpp"
#include "provisioning/service.hpp"
#include "provisioning/session.hpp"
#include "storage/store.hpp"
#include "wifi/activation.hpp"
#include <functional>
#include <memory>
#include <optional>

namespace hop::daemon {

/** What main does after ProvisioningController::start(). */
enum class StartupResult {
    /** Start BLE setup. */
    Serve,
    /** Setup was finished on an earlier boot. Exit successfully without BLE. */
    AlreadyCompleted,
    /** The saved state is unreadable. Exit with a failure so that systemd retries. */
    StorageError,
};

/** Generate a random, non-null NetworkManager profile UUID. */
[[nodiscard]]
ConnectionUuid generate_profile_uuid();

/**
 * Connects the provisioning machine to storage, Wi-Fi, BLE and systemd.
 *
 * Each handler turns its input into an event, asks the machine for an answer and carries it
 * out. The controller makes no decisions of its own. Credentials never reach the machine:
 * StartWifi moves them to the Wi-Fi adapter, otherwise they are destroyed with the request.
 */
class ProvisioningController {
  public:
    using UuidGenerator = std::function<ConnectionUuid()>;

    /** @param new_uuid Source of profile UUIDs, replaceable in tests. */
    ProvisioningController(std::unique_ptr<WifiActivation> wifi, ProvisioningStore& store,
                           ProvisioningService& service,
                           UuidGenerator new_uuid = generate_profile_uuid);

    ProvisioningController(const ProvisioningController&) = delete;
    ProvisioningController& operator=(const ProvisioningController&) = delete;

    /**
     * Load the saved state and resume an interrupted Wi-Fi connection. Requests that arrive
     * before this are dropped.
     */
    [[nodiscard]]
    StartupResult start();

    void handle_configure(provisioning::Configure request,
                          std::weak_ptr<ProvisioningSession> session);

    void handle_get_result(provisioning::GetResult query,
                           std::weak_ptr<ProvisioningSession> session);

    void handle_acknowledge(provisioning::Acknowledge ack,
                            std::weak_ptr<ProvisioningSession> session);

  private:
    /**
     * Drop the request if setup has stopped or the session has closed. Otherwise make it the
     * current session, which receives every reply.
     *
     * @return True if the request should be handled.
     */
    [[nodiscard]]
    bool begin_request(const std::weak_ptr<ProvisioningSession>& session);

    /** Called by the Wi-Fi adapter when a Wi-Fi connection ends. */
    void handle_wifi_finished(const ActivationId& activation,
                              std::optional<provisioning::ResultCode> failure);

    /**
     * Save and enter next_state, then execute actions. If the save fails, execute
     * if_save_fails instead and keep the current state.
     *
     * @param credentials Credentials of the current Configure request, if any.
     */
    void apply(const Transition& transition,
               std::optional<wifi::WifiCredentials> credentials = std::nullopt);

    /**
     * Execute actions in order. Stops after FinishWithSuccess or FinishWithFailure.
     *
     * @param credentials Moved to the Wi-Fi adapter by StartWifi.
     */
    void execute(const Actions& actions, std::optional<wifi::WifiCredentials>& credentials);

    /**
     * Build the adapter callback for one Wi-Fi connection. It carries the activation, so the
     * machine can tell the current connection from a stale one.
     */
    [[nodiscard]]
    WifiActivation::Completion completion_for(const ActivationId& activation);

    ProvisioningStore& m_store;
    ProvisioningService& m_service;
    UuidGenerator m_new_uuid;
    std::optional<ProvisioningMachine> m_machine;
    /** False before start() and after FinishWithSuccess or FinishWithFailure. Requests are then
     * dropped. */
    bool m_serving = false;
    /** The session of the latest request. Receives every reply, including a later Result. */
    std::weak_ptr<ProvisioningSession> m_session;
    // Declared last so it is destroyed first and cancels callbacks into this object.
    std::unique_ptr<WifiActivation> m_wifi;
};

} // namespace hop::daemon

#endif // HOP_DAEMON_SRC_PROVISIONING_CONTROLLER_HPP
