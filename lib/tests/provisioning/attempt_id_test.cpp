#include "hop/provisioning/attempt_id.hpp"
#include <limits>
#include <type_traits>

using hop::provisioning::AttemptId;

static_assert(std::is_unsigned_v<AttemptId>);
static_assert(std::numeric_limits<AttemptId>::digits == 64);
