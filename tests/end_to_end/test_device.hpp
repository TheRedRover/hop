#ifndef HOP_TESTS_END_TO_END_TEST_DEVICE_HPP
#define HOP_TESTS_END_TO_END_TEST_DEVICE_HPP

#include "ble/connection.hpp"
#include "fake_network_manager.hpp"
#include "hop/security/tls_session.hpp"
#include "provisioning/controller.hpp"
#include "provisioning/service.hpp"
#include <chrono>
#include <condition_variable>
#include <future>
#include <memory>
#include <mutex>
#include <systemd/sd-event.h>
#include <thread>

namespace hop::end_to_end {

/**
 * Runs hopd's own parts on an event loop thread, as hopd runs them: the controller, the
 * NetworkManager adapter and one TLS connection per link. Only NetworkManager is a fake, and
 * links arrive over socket pairs in place of the L2CAP listener.
 */
class TestDevice final : private hop::daemon::provisioning::Service {
  public:
    /** Answers like NetworkManager. Configure it before start(). */
    hop::daemon::wifi::fake::FakeNetworkManager network_manager;

    /** Keep the credentials that configurators must prove. */
    explicit TestDevice(hop::security::TlsCredentials credentials)
        : m_credentials(std::move(credentials)) {}

    TestDevice(const TestDevice&)            = delete;
    TestDevice& operator=(const TestDevice&) = delete;

    /** Stop the thread before the fake goes away. */
    ~TestDevice() override;

    /** Start the fake and the device thread. Return false if setup fails. */
    [[nodiscard]]
    bool start();

    /** Stop the device thread. Calling it again does nothing. */
    void stop();

    /**
     * Hand the device end of a new link to the event loop, which accepts it as the listener
     * would. A new link replaces the previous one.
     */
    void connect(int fd);

    /** Wait until the controller ends setup successfully. Return false on timeout. */
    [[nodiscard]]
    bool wait_for_setup_complete(std::chrono::milliseconds timeout);

  private:
    /** Record a successful end of setup and stop the loop, which closes the link as hopd does. */
    void complete_setup() override;

    /** Record a failed end of setup. Tests that reach it fail on their outcome. */
    void finish_with_failure() override {}

    /** Build hopd's parts and run the loop until stop(). Runs on the thread. */
    void run(std::promise<int>& ready);

    /** Accept the links that connect() handed over. */
    static int on_links(sd_event_source* source, int fd, std::uint32_t events, void* userdata);

    hop::security::TlsCredentials m_credentials;

    // Used only by the device thread while it runs.
    sd_event* m_loop = nullptr;
    std::unique_ptr<hop::daemon::provisioning::Controller> m_controller;
    std::shared_ptr<hop::daemon::ble::Connection> m_connection;

    std::mutex m_mutex; // Guards m_setup_complete.
    std::condition_variable m_completed;
    bool m_setup_complete = false;

    int m_links[2] = {-1, -1}; // connect() writes the fds of new links, and the loop reads them.
    int m_stop_fd  = -1;
    std::thread m_thread;
};

} // namespace hop::end_to_end

#endif // HOP_TESTS_END_TO_END_TEST_DEVICE_HPP
