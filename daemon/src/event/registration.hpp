#ifndef HOP_DAEMON_SRC_EVENT_REGISTRATION_HPP
#define HOP_DAEMON_SRC_EVENT_REGISTRATION_HPP

#include "handle.hpp"
#include <systemd/sd-bus.h>
#include <systemd/sd-event.h>

namespace hop::daemon::event {

/** A pending D-Bus call or signal match. Releasing it cancels the callback. */
using BusSlot = Handle<sd_bus_slot, sd_bus_slot_unref>;

/** A socket watch or timer. Releasing it disables the source, so its callback never runs. */
using Source = Handle<sd_event_source, sd_event_source_disable_unref>;

} // namespace hop::daemon::event

#endif // HOP_DAEMON_SRC_EVENT_REGISTRATION_HPP
