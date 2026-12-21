#ifndef HOP_DAEMON_SRC_DEVICE_DEVICE_ID_READER_HPP
#define HOP_DAEMON_SRC_DEVICE_DEVICE_ID_READER_HPP

#include <iosfwd>
#include <optional>
#include <string>

namespace hop::daemon::device {

/** Return the ID if the stream contains one valid ID with an optional final newline. */
[[nodiscard]]
std::optional<std::string> read_device_id(std::istream& input);

} // namespace hop::daemon::device

#endif // HOP_DAEMON_SRC_DEVICE_DEVICE_ID_READER_HPP
