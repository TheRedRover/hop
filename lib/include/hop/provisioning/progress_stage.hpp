#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_PROGRESS_STAGE_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_PROGRESS_STAGE_HPP

#include <cstdint>

namespace hop::provisioning {

/** Nonterminal stages in Progress messages. The configurator treats unknown ones as ongoing. */
enum class ProgressStage : std::uint64_t {
    /** The device is connecting to the access point. */
    Connecting = 1,
    /** The device is waiting for a usable IP address. */
    ObtainingAddress = 2,
};

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_PROGRESS_STAGE_HPP
