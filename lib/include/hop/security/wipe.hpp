#ifndef HOP_LIB_INCLUDE_HOP_SECURITY_WIPE_HPP
#define HOP_LIB_INCLUDE_HOP_SECURITY_WIPE_HPP

#include <cstddef>

namespace hop::security {

/** Overwrite memory that held a secret, in a way the compiler cannot optimise away. */
void wipe_memory(void* data, std::size_t size) noexcept;

} // namespace hop::security

#endif // HOP_LIB_INCLUDE_HOP_SECURITY_WIPE_HPP
