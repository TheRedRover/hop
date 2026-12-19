#ifndef HOP_DAEMON_SRC_STORAGE_FILE_STORE_HPP
#define HOP_DAEMON_SRC_STORAGE_FILE_STORE_HPP

#include "storage/store.hpp"
#include <filesystem>
#include <string>
#include <string_view>

namespace hop::daemon {

/** Keep the provisioning state in one file inside an existing daemon-owned directory. */
class FileProvisioningStore final : public ProvisioningStore {
  public:
    /** Set the state file path. Its parent directory must already exist. */
    explicit FileProvisioningStore(const std::filesystem::path& path);

    /**
     * Read the state file.
     *
     * @return The decoded state, IdleState if the file is missing, or std::nullopt if
     *         the directory is inaccessible, the read fails or the contents are invalid.
     */
    [[nodiscard]]
    std::optional<ProvisioningState> load() const noexcept override;

    /**
     * Write the state to a temporary file and atomically replace the state file.
     *
     * @return True after both the file and its directory have been synced.
     *         If the directory sync fails, the new file is visible but the call returns false.
     */
    [[nodiscard]]
    bool save(const ProvisioningState& state) noexcept override;

  private:
    /** Publish the supplied bytes only after the temporary file has been synced and closed. */
    [[nodiscard]]
    bool replace_file(std::string_view record) noexcept;

    std::filesystem::path m_directory;
    std::filesystem::path m_filename;
    std::string m_temporary_path;
};

} // namespace hop::daemon

#endif // HOP_DAEMON_SRC_STORAGE_FILE_STORE_HPP
