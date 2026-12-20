#ifndef HOP_DAEMON_SRC_PROVISIONING_CONTROLLER_HPP
#define HOP_DAEMON_SRC_PROVISIONING_CONTROLLER_HPP

#include "provisioning/request_handler.hpp"
#include "provisioning/service.hpp"
#include "provisioning/session.hpp"
#include "provisioning/state_machine.hpp"
#include "storage/store.hpp"
#include "wifi/activation.hpp"
#include <functional>
#include <memory>
#include <optional>
#include <string_view>

namespace hop::daemon::provisioning {

/** What main does after Controller::start(). */
enum class StartupResult {
    /** Setup is not finished yet. Start BLE and handle requests. */
    RunSetup,
    /** Setup was finished on an earlier boot. Exit successfully without BLE. */
    AlreadyCompleted,
    /** The saved state is unreadable. Exit with a failure so that systemd retries. */
    StorageError,
};

/** Generate a random, non-null NetworkManager profile UUID. */
[[nodiscard]]
wifi::ConnectionUuid generate_profile_uuid();

/**
 * Connects the provisioning machine to storage, Wi-Fi, BLE and systemd.
 *
 * Each handler turns its input into an event, asks the machine for an answer and carries it
 * out. The controller makes no decisions of its own. Credentials never reach the machine:
 * StartWifi moves them to the Wi-Fi adapter, otherwise they are destroyed with the request.
 */
class Controller final : public RequestHandler {
  public:
    using UuidGenerator = std::function<wifi::ConnectionUuid()>;

    /** @param new_uuid Source of profile UUIDs, replaceable in tests. */
    Controller(std::unique_ptr<wifi::Activation> wifi, storage::Store& store, Service& service,
               UuidGenerator new_uuid = generate_profile_uuid);

    Controller(const Controller&) = delete;
    Controller& operator=(const Controller&) = delete;

    /**
     * Load the saved state and resume an interrupted Wi-Fi connection. Requests that arrive
     * before this are dropped.
     */
    [[nodiscard]]
    StartupResult start();

    void handle_configure(hop::provisioning::Configure request,
                          std::weak_ptr<Session> session) override;

    void handle_get_result(hop::provisioning::GetResult query,
                           std::weak_ptr<Session> session) override;

    void handle_acknowledge(hop::provisioning::Acknowledge ack,
                            std::weak_ptr<Session> session) override;

  private:
    /** Ignore requests after shutdown or from an expired session. */
    [[nodiscard]]
    bool accept_request_from(const std::weak_ptr<Session>& session) const;

    /** The Wi-Fi adapter reports that a Wi-Fi connection ended. */
    void on_wifi_finished(const wifi::ActivationId& activation,
                          std::optional<hop::provisioning::ResultCode> failure);

    /**
     * Save and enter next_state, then run actions. If the save fails, run
     * if_save_fails instead and keep the current state.
     *
     * @param credentials Credentials of the current Configure request, if any.
     */
    void apply_transition(const Transition& transition, std::weak_ptr<Session> recipient,
                          std::optional<hop::wifi::WifiCredentials> credentials = std::nullopt);

    /**
     * Run actions in order. Stops after FinishWithSuccess or FinishWithFailure.
     *
     * @param credentials Moved to the Wi-Fi adapter by StartWifi.
     */
    void run_actions(const Actions& actions, std::weak_ptr<Session> recipient = {},
                     std::optional<hop::wifi::WifiCredentials> credentials = std::nullopt);

    /** Consume the accepted credentials once. */
    void start_wifi(wifi::ActivationId activation,
                    std::optional<hop::wifi::WifiCredentials>& credentials);

    /** Recover the saved attempt without starting another connection. */
    void recover_wifi(const FindWifiOutcome& find);

    /** Log why the setup cannot go on, stop handling requests and stop the daemon. */
    void finish_with_failure(std::string_view reason);

    /**
     * Build the adapter callback for one Wi-Fi connection. It carries the activation, so the
     * machine can tell the current connection from a stale one.
     */
    [[nodiscard]]
    wifi::Activation::Callbacks make_wifi_callbacks(const wifi::ActivationId& activation);

    storage::Store& m_store;
    Service& m_service;
    UuidGenerator m_new_uuid;
    /** Idle until start() restores the saved state. Requests are dropped before that. */
    StateMachine m_machine{IdleState{}};
    /** True from a RunSetup start() until a Finish action. Requests are dropped otherwise. */
    bool m_setup_running = false;
    /** Only Accepted and matching Progress replies subscribe a session to the outcome. */
    std::weak_ptr<Session> m_waiter;

    // Declared last so it is destroyed first and cancels callbacks into this object.
    std::unique_ptr<wifi::Activation> m_wifi;
};

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_CONTROLLER_HPP
