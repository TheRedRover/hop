#ifndef HOP_DAEMON_SRC_PROVISIONING_SERVICE_HPP
#define HOP_DAEMON_SRC_PROVISIONING_SERVICE_HPP

namespace hop::daemon::provisioning {

/** Ends provisioning and chooses how hopd exits. */
class Service {
  public:
    /** Release the service through this interface. */
    virtual ~Service() = default;

    /** Record that setup is complete and stop hopd successfully. */
    virtual void complete_setup() = 0;

    /** Stop hopd with a failure status, so that systemd can restart it. */
    virtual void finish_with_failure() = 0;
};

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_SERVICE_HPP
