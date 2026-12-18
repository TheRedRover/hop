#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_ATTEMPT_ID_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_ATTEMPT_ID_HPP

#include <cstdint>

namespace hop::provisioning {

/** Identify one provisioning attempt across reconnects. */
using AttemptId = std::uint64_t;

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_ATTEMPT_ID_HPP
