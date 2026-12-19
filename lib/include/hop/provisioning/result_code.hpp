#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_RESULT_CODE_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_RESULT_CODE_HPP

#include <cstdint>

namespace hop::provisioning {

/** Failure codes carried by Result messages. */
enum class ResultCode : std::uint64_t {
    Interrupted = 1,
};

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_RESULT_CODE_HPP
