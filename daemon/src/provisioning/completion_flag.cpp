#include "provisioning/completion_flag.hpp"
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace hop::daemon::provisioning {

int read_completion_flag(const char* directory) {
    const int directory_fd = open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (directory_fd < 0) {
        return -errno;
    }

    // A symbolic link could point anywhere, so only a regular file counts.
    struct stat info {};
    const int result =
        fstatat(directory_fd, COMPLETION_FLAG_NAME.data(), &info, AT_SYMLINK_NOFOLLOW);
    const int error = errno;
    close(directory_fd);

    if (result < 0) {
        return error == ENOENT ? 0 : -error;
    }

    return S_ISREG(info.st_mode) ? 1 : -EINVAL;
}

int write_completion_flag(const char* directory) {
    const int directory_fd = open(directory, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (directory_fd < 0) {
        return -errno;
    }

    // O_EXCL refuses to follow or reuse whatever already has the name.
    const int file = openat(directory_fd, COMPLETION_FLAG_NAME.data(),
                            O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    int result     = file < 0 ? -errno : 0;

    if (file >= 0 && close(file) < 0) {
        result = -errno;
    }

    // The file is empty, so the new directory entry is the whole record.
    if (result == 0 && fsync(directory_fd) < 0) {
        result = -errno;
    }

    close(directory_fd);
    return result;
}

} // namespace hop::daemon::provisioning
