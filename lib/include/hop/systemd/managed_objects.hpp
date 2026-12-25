#ifndef HOP_LIB_INCLUDE_HOP_SYSTEMD_MANAGED_OBJECTS_HPP
#define HOP_LIB_INCLUDE_HOP_SYSTEMD_MANAGED_OBJECTS_HPP

#include <functional>
#include <string_view>
#include <systemd/sd-bus.h>

namespace hop::systemd {

/**
 * Called for each interface of each object, with the message at the interface's properties,
 * a{sv}. It must read or skip them, and returns a negative errno-style value to stop.
 */
using InterfaceVisitor = std::function<int(std::string_view path, std::string_view interface,
                                           sd_bus_message* properties)>;

/**
 * Called for each property, with the message at its value, a variant. It must read or skip
 * the value, and returns a negative errno-style value to stop.
 */
using PropertyVisitor = std::function<int(std::string_view name, sd_bus_message* value)>;

/**
 * Read a GetManagedObjects reply, a{oa{sa{sv}}}: every object of a service, such as BlueZ, with
 * its interfaces and their properties.
 *
 * @param reply A message positioned at the reply's array.
 * @param visit Reads or skips the properties of each interface.
 * @return 0, the first negative value from visit, or a negative errno-style value for a malformed
 *         reply.
 */
[[nodiscard]]
int read_managed_objects(sd_bus_message* reply, const InterfaceVisitor& visit);

/**
 * Read a dictionary of properties, a{sv}, as D-Bus services return them.
 *
 * @param message A message positioned at the dictionary.
 * @param visit Reads or skips the value of each property.
 * @return 0, the first negative value from visit, or a negative errno-style value for a malformed
 *         message.
 */
[[nodiscard]]
int read_properties(sd_bus_message* message, const PropertyVisitor& visit);

} // namespace hop::systemd

#endif // HOP_LIB_INCLUDE_HOP_SYSTEMD_MANAGED_OBJECTS_HPP
