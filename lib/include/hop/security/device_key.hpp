#ifndef HOP_LIB_INCLUDE_HOP_SECURITY_DEVICE_KEY_HPP
#define HOP_LIB_INCLUDE_HOP_SECURITY_DEVICE_KEY_HPP

#include "hop/security/secret.hpp"
#include <string>

namespace hop::security {

/** What both peers need for a TLS session: the device ID and its setup secret. */
struct DeviceKey {
    /** The PSK identity. The configurator offers it, and the device accepts only its own. */
    std::string device_id;
    /** The pre-shared key. */
    Secret setup_secret;
};

} // namespace hop::security

#endif // HOP_LIB_INCLUDE_HOP_SECURITY_DEVICE_KEY_HPP
