#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_REPLY_TEXT_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_REPLY_TEXT_HPP

#include "hop/provisioning/message_codec.hpp"
#include <string>

namespace hop::provisioning {

/**
 * Describe a reply for people, such as "accepted 42" or "result 42: AuthenticationFailed".
 * hop-cli prints these lines and hopd logs them, so both sides of a session read the same.
 */
[[nodiscard]]
std::string to_string(const Reply& reply);

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_REPLY_TEXT_HPP
