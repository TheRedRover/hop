#include <hop/provisioning/accepted.hpp>
#include <hop_encode.h>

namespace hop::provisioning {

std::optional<std::size_t> encode_accepted(AttemptId id, std::span<std::uint8_t> output) noexcept {
    if (output.empty()) {
        return std::nullopt;
    }

    const accepted message{id};
    std::size_t written = 0;
    if (cbor_encode_accepted(output.data(), output.size(), &message, &written) != ZCBOR_SUCCESS) {
        return std::nullopt;
    }

    return written;
}

} // namespace hop::provisioning
