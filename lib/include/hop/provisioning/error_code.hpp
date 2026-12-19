#ifndef HOP_LIB_INCLUDE_HOP_PROVISIONING_ERROR_CODE_HPP
#define HOP_LIB_INCLUDE_HOP_PROVISIONING_ERROR_CODE_HPP

#include <cstdint>

namespace hop::provisioning {

/** Reasons the device rejects a request. Error messages carry them on the wire. */
enum class ErrorCode : std::uint64_t {
    /** The SSID or authentication settings failed local validation. */
    InvalidCredentials = 1,
    /** An active attempt blocks all Configure requests, including duplicates. */
    AttemptActive = 2,
    /** The request reuses the ID of the last failed attempt. */
    AttemptAlreadyCompleted = 3,
    /** Setup succeeded and this operation is no longer allowed. */
    ConfigurationClosed = 4,
    /** The device could not confirm that its state was saved. */
    StorageWriteFailed = 5,
    /** No active or retained attempt matches the queried ID. */
    UnknownAttempt = 6,
};

} // namespace hop::provisioning

#endif // HOP_LIB_INCLUDE_HOP_PROVISIONING_ERROR_CODE_HPP
