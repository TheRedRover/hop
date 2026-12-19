#ifndef HOP_DAEMON_SRC_WIFI_CONNECTION_UUID_HPP
#define HOP_DAEMON_SRC_WIFI_CONNECTION_UUID_HPP

#include <array>

namespace hop::daemon::wifi {

/** NetworkManager profile UUID in its 16-byte binary representation. */
using ConnectionUuid = std::array<unsigned char, 16>;

} // namespace hop::daemon::wifi

#endif // HOP_DAEMON_SRC_WIFI_CONNECTION_UUID_HPP
