#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_PROGRESS_STAGE_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_PROGRESS_STAGE_HPP

#include <cstdint>
#include <string_view>

namespace hop::provisioning {

/** Nonterminal stages in Progress messages. The configurator treats unknown ones as ongoing. */
enum class ProgressStage : std::uint64_t {
    /** The device is joining the network, which includes getting an IP address. */
    Connecting = 1,
};

/** Return a diagnostic name for a progress stage. */
[[nodiscard]]
constexpr std::string_view to_string(ProgressStage stage) noexcept {
    switch (stage) {
        case ProgressStage::Connecting:
            return "Connecting";
    }

    return "Unknown";
}

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_PROGRESS_STAGE_HPP
