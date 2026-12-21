#include "provisioning/completion_flag.hpp"
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace hop::daemon::provisioning {
namespace {

constexpr char FLAG_NAME[] = "configured";

} // namespace

CompletionFlag::CompletionFlag(const char* directory)
    : m_directory(open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) {
    if (m_directory < 0) {
        m_directory = -errno;
    }
}

CompletionFlag::~CompletionFlag() {
    if (m_directory >= 0) {
        close(m_directory);
    }
}

int CompletionFlag::status() const {
    if (m_directory < 0) {
        return m_directory;
    }

    struct stat info {};
    if (fstatat(m_directory, FLAG_NAME, &info, AT_SYMLINK_NOFOLLOW) < 0) {
        return errno == ENOENT ? 0 : -errno;
    }

    return S_ISREG(info.st_mode) ? 1 : -EINVAL;
}

int CompletionFlag::create() const {
    if (m_directory < 0) {
        return m_directory;
    }

    // The name itself is the entire record. Exclusive creation publishes it in one step.
    const int file = openat(m_directory, FLAG_NAME, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (file < 0) {
        return -errno;
    }

    if (close(file) < 0 || fsync(m_directory) < 0) {
        return -errno;
    }

    return 0;
}

} // namespace hop::daemon::provisioning
