#include "storage/file_store.hpp"
#include "storage/state_codec.hpp"
#include <algorithm>
#include <cerrno>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace hop::daemon {
namespace {

/** Own a file or directory descriptor until it is closed. */
class FileDescriptor {
  public:
    explicit FileDescriptor(int fd) noexcept : m_fd(fd) {}

    ~FileDescriptor() {
        if (m_fd >= 0) {
            ::close(m_fd);
        }
    }

    FileDescriptor(const FileDescriptor&) = delete;
    FileDescriptor& operator=(const FileDescriptor&) = delete;

    /** Return the descriptor without transferring ownership, or -1 if unavailable. */
    [[nodiscard]]
    int get() const noexcept {
        return m_fd;
    }

    /** Close once and return false on error. The destructor will skip this descriptor. */
    [[nodiscard]]
    bool close() noexcept {
        return ::close(std::exchange(m_fd, -1)) == 0;
    }

  private:
    int m_fd;
};

} // namespace

/** Open the state file's parent directory. An empty path selects the current directory. */
static FileDescriptor open_directory(const std::filesystem::path& path) {
    return FileDescriptor{
        open(path.empty() ? "." : path.c_str(), O_DIRECTORY | O_RDONLY | O_CLOEXEC)};
}

FileProvisioningStore::FileProvisioningStore(const std::filesystem::path& path)
    : m_directory(path.parent_path()), m_filename(path.filename()),
      m_temporary_path(path.native() + ".XXXXXX") {}

std::optional<ProvisioningState> FileProvisioningStore::load() const noexcept {
    const auto directory = open_directory(m_directory);
    if (directory.get() < 0) {
        return std::nullopt;
    }

    FileDescriptor file{openat(directory.get(), m_filename.c_str(),
                               O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)};
    if (file.get() < 0) {
        if (errno == ENOENT) {
            return IdleState{};
        }
        return std::nullopt;
    }

    struct stat status {};
    state_codec::RecordBuffer data;
    if (fstat(file.get(), &status) != 0 || !S_ISREG(status.st_mode) || status.st_size <= 0 ||
        status.st_size > static_cast<off_t>(data.size())) {
        return std::nullopt;
    }

    const auto count = read(file.get(), data.data(), data.size());
    if (!file.close() || count != status.st_size) {
        return std::nullopt;
    }
    return state_codec::decode(std::string_view(data.data(), count));
}

bool FileProvisioningStore::save(const ProvisioningState& state) noexcept {
    state_codec::RecordBuffer buffer;
    const auto size = state_codec::encode(buffer, state);
    if (!size) {
        return false;
    }

    return replace_file(std::string_view(buffer.data(), *size));
}

bool FileProvisioningStore::replace_file(std::string_view record) noexcept {
    if (m_filename.empty() || m_temporary_path.size() < 6) {
        return false;
    }

    const auto directory = open_directory(m_directory);
    if (directory.get() < 0) {
        return false;
    }

    // Create the replacement on the same filesystem with owner-only permissions.
    // mkostemp overwrites the six placeholders on each call.
    std::fill_n(m_temporary_path.end() - 6, 6, 'X');
    FileDescriptor file{mkostemp(m_temporary_path.data(), O_CLOEXEC)};
    if (file.get() < 0) {
        return false;
    }

    const auto count = write(file.get(), record.data(), record.size());
    const bool written = count == static_cast<ssize_t>(record.size());
    const bool synced = written && fsync(file.get()) == 0;
    if (!file.close() || !synced) {
        unlink(m_temporary_path.c_str());
        return false;
    }

    // Publish the complete file in a single rename.
    if (renameat(AT_FDCWD, m_temporary_path.c_str(), directory.get(), m_filename.c_str()) != 0) {
        unlink(m_temporary_path.c_str());
        return false;
    }

    // The replacement is visible now. Sync the directory entry for crash recovery.
    return fsync(directory.get()) == 0;
}

} // namespace hop::daemon
