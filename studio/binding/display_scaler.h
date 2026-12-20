#pragma once
// The display scaler as an upscale provider (R-0670).
//
// The world is presented at its internal size straight to a display plane that the
// scanout hardware scales to the output, and the HUD goes to its own native-size plane
// with per-pixel alpha above it. The GPU then never writes an output-size world image.
// This works only where the scanout hardware composes the planes itself:
//   Pi 5 (vc4 HVS): every plane scales (polyphase filter) and blends with alpha.
//   Haswell (i915): the pipe panel fitter scales the whole pipe, but the sprite plane
//                   cannot scale and no plane blends per pixel, so the HUD would be
//                   scaled with the world. Quality first: not offered there.
// The compositor must also hand both surfaces to planes untouched. That is proved per
// frame by wp_presentation feedback (ZERO_COPY). Until enough frames prove it the
// machine lacks `display_planes`, and the graph never sees the provider. A composited
// frame after the grant fails the provider, and the graph falls back without a step.
#include <string>

namespace display_scaler {

struct Hardware {
	bool scaled_plane = false;  // a plane whose source size may differ from its destination
	bool alpha_overlay = false; // a second plane above it with per-pixel alpha
	bool pipe_scaler = false;   // a scaler for the whole pipe (panel fitter)
};

enum class Route { None, Planes, Pipe };

// Which display route can carry the world while the HUD stays native.
inline Route route(const Hardware &hw, bool hud_native) {
	if (hw.scaled_plane && hw.alpha_overlay) return Route::Planes;
	if (hw.pipe_scaler && !hud_native) return Route::Pipe; // the HUD rides the scaler
	return Route::None;
}

// One presented frame, as wp_presentation feedback reported it.
struct Frame {
	bool world_zero_copy = false;
	bool hud_zero_copy = false;
	bool presented = true; // false: discarded
};

// Grants `display_planes` after `need` consecutive presented frames on which both
// surfaces went to planes untouched, and fails the provider on the first composited
// frame after that. A failed provider is not tried again until something changes
// (a new machine key), which is the dispatcher's own rule.
class Qualifier {
public:
	static constexpr int need = 120; // two seconds at 60 Hz

	// The dispatcher line this frame calls for: "" for none.
	std::string frame(const Frame &f) {
		if (!f.presented || lost) return "";
		const bool direct = f.world_zero_copy && f.hud_zero_copy;
		if (granted) {
			if (direct) return "";
			lost = true;
			return "fail upscale display";
		}
		run = direct ? run + 1 : 0;
		if (run < need) return "";
		granted = true;
		return "";
	}
	bool has() const { return granted && !lost; }
	// Appended to the machine line's has= list.
	const char *capability() const { return has() ? ",display_planes" : ""; }
	void reset() { run = 0; granted = lost = false; }

private:
	int run = 0;
	bool granted = false, lost = false;
};

} // namespace display_scaler
