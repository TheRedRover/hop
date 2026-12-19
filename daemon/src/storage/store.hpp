#ifndef HOP_DAEMON_SRC_STORAGE_STORE_HPP
#define HOP_DAEMON_SRC_STORAGE_STORE_HPP

#include "provisioning/state.hpp"
#include <optional>

namespace hop::daemon {

/** Durable storage for the provisioning state. */
class ProvisioningStore {
  public:
    virtual ~ProvisioningStore() = default;

    /**
     * Read the last saved state.
     *
     * @return The state, IdleState if none was ever saved, or std::nullopt on error.
     */
    [[nodiscard]]
    virtual std::optional<ProvisioningState> load() const noexcept = 0;

    /**
     * Replace the saved state.
     *
     * @return True only when the write is durable.
     */
    [[nodiscard]]
    virtual bool save(const ProvisioningState& state) noexcept = 0;
};

} // namespace hop::daemon

#endif // HOP_DAEMON_SRC_STORAGE_STORE_HPP
