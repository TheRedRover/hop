#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_REPLY_TEXT_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_REPLY_TEXT_HPP

#include "hop/provisioning/messages.hpp"
#include <string>

namespace hop::provisioning {

/**
 * Describe a reply for people, such as "accepted 42" or "result 42: AuthenticationFailed".
 * The device and the configurator share this format, so their logs of a session read the same.
 */
[[nodiscard]]
std::string to_string(const Reply& reply);

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_REPLY_TEXT_HPP
