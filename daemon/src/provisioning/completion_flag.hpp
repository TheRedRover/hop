#ifndef HOP_DAEMON_SRC_PROVISIONING_COMPLETION_FLAG_HPP
#define HOP_DAEMON_SRC_PROVISIONING_COMPLETION_FLAG_HPP

namespace hop::daemon::provisioning {

/** The configured file records the acknowledgement across boots. Its contents are ignored. */
class CompletionFlag {
  public:
    /** Open the systemd state directory once. status() reports any error. */
    explicit CompletionFlag(const char* directory);

    /** Close the directory descriptor while leaving the flag on disk. */
    ~CompletionFlag();

    CompletionFlag(const CompletionFlag&) = delete;
    CompletionFlag& operator=(const CompletionFlag&) = delete;

    /** Return 1 for a regular file, 0 for a missing flag or a negative errno on failure. */
    [[nodiscard]]
    int status() const;

    /** Create the flag and sync its directory entry. Return zero or a negative errno. */
    [[nodiscard]]
    int create() const;

  private:
    int m_directory;
};

} // namespace hop::daemon::provisioning

#endif // HOP_DAEMON_SRC_PROVISIONING_COMPLETION_FLAG_HPP
