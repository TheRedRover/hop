#ifndef HOP_DAEMON_SRC_PROVISIONING_SERVICE_HPP
#define HOP_DAEMON_SRC_PROVISIONING_SERVICE_HPP

namespace hop::daemon::provisioning {

/** Finish setup and choose the daemon's exit status. */
class Service {
  public:
    /** Release the service without signalling setup completion. */
    virtual ~Service() = default;

    /** Record the acknowledgement and stop the loop, failing if the flag cannot be created. */
    virtual void complete_setup() = 0;

    /** Request an event loop exit with a failure status. */
    virtual void finish_with_failure() = 0;
};

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_SERVICE_HPP
