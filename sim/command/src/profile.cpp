// Command native simulation core (GPL v2 or later). See profile.h.
#include "commandsim/profile.h"

#ifdef COMMANDSIM_TRACY

#include <vector>

#include <tracy/TracyC.h>

namespace commandsim {

namespace {
thread_local std::vector<TracyCZoneCtx> zones;
}

void ProfileZoneBegin(const char* name, size_t length) {
	const uint64_t loc = ___tracy_alloc_srcloc_name(0, "commandsim", 6, name, length, name, length, 0);
	zones.push_back(___tracy_emit_zone_begin_alloc(loc, 1));
}

void ProfileZoneEnd() {
	if (zones.empty()) return;
	___tracy_emit_zone_end(zones.back());
	zones.pop_back();
}

size_t ProfileDepth() { return zones.size(); }

void ProfileUnwind(size_t depth) { while (zones.size() > depth) ProfileZoneEnd(); }

void ProfileMessage(const char* text, size_t length) { ___tracy_emit_message(text, length, 0); }

void ProfileFrame() { ___tracy_emit_frame_mark("sim frame"); }

}  // namespace commandsim

#endif
