#ifndef HOP_DAEMON_SRC_PROVISIONING_SERVICE_HPP
#define HOP_DAEMON_SRC_PROVISIONING_SERVICE_HPP

namespace hop::daemon::provisioning {

/** Control the BLE setup service and the daemon's exit status. */
class Service {
  public:
    virtual ~Service() = default;

    /** Stop the event loop. main then exits with a success status. */
    virtual void finish_with_success() = 0;

    /** Stop the event loop. main then exits with a failure status. */
    virtual void finish_with_failure() = 0;
};

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_SERVICE_HPP
