#pragma once

#include "core/config/project_settings.h"
#include "core/os/os.h"
#include "servers/rendering/rendering_device.h"

// One mode: one clustered forward renderer (Forward+'s) on every machine with a RenderingDevice. Its core is either
// "full" (exactly Forward+) or "lean": the same lights, clusters and materials inside the limits every Vulkan 1.0
// device keeps (16 sampled textures and 8 storage buffers a stage, 16 varyings), with every screen-space, GI,
// volumetric and traced pass compiled out, a 4-byte color target and, where nothing reads the picture half way, the
// whole 3D picture in a single render pass.
// Chosen by --rendering-method one, rendering/renderer/rendering_method="one" or GODOT_ONE_MODE=auto|full|lean.
class OneMode {
	static inline int state = -1; // 0 off, 1 full, 2 lean.
	static inline bool asked = false;

	static int _find() {
		String want = OS::get_singleton()->get_environment("GODOT_ONE_MODE");
		if (want.is_empty()) {
			if (!asked) {
				return 0;
			}
			want = ProjectSettings::get_singleton()->get_setting("rendering/one_mode/core", "auto");
		}
		if (want == "lean") {
			return 2;
		}
		if (want == "auto" && RD::get_singleton()->limit_get(RD::LIMIT_MAX_TEXTURES_PER_SHADER_STAGE) < 48) {
			return 2;
		}
		return want == "off" ? 0 : 1;
	}

public:
	static void ask() { asked = true; }
	static bool enabled() {
		if (state < 0) {
			state = _find();
			if (OS::get_singleton()->get_environment("GODOT_ONE_MODE") == "auto") {
				OS::get_singleton()->set_environment("GODOT_ONE_MODE", state == 2 ? "lean" : "full");
			}
		}
		return state > 0;
	}
	static bool lean() { return enabled() && state == 2; }
	// Lean lit: the lit path cut to what a tile GPU with a small register file runs (one sun, hard shadow, two local
	// lights). GODOT_ONE_LEAN_LIT=0|1, else rendering/one_mode/lean_lit (auto: on for a V3D or VideoCore device).
	static bool lean_lit() {
		if (!lean()) {
			return false;
		}
		String want = OS::get_singleton()->get_environment("GODOT_ONE_LEAN_LIT");
		if (want.is_empty()) {
			want = String(ProjectSettings::get_singleton()->get_setting("rendering/one_mode/lean_lit", "auto"));
		}
		if (want == "auto") {
			const String name = RD::get_singleton()->get_device_name().to_lower();
			return name.contains("v3d") || name.contains("videocore");
		}
		return want == "1" || want == "true" || want == "on";
	}
	// Explicit half precision (Mobile's #107119 idea, in the one clustered core): lights and material maths in 16-bit floats
	// where the device has them (a Pi's V3D is register-bound, 16-bit values take half the registers). GODOT_ONE_FP16=0|1, else
	// rendering/one_mode/fp16 (off by default: on a Pi 5 it gained nothing, 55.0 against 55.1 ms; \"auto\" is on for a V3D or VideoCore device).
	static bool fp16() {
		if (!lean() || !RD::get_singleton()->has_feature(RD::SUPPORTS_HALF_FLOAT)) {
			return false;
		}
		String want = OS::get_singleton()->get_environment("GODOT_ONE_FP16");
		if (want.is_empty()) {
			want = String(ProjectSettings::get_singleton()->get_setting("rendering/one_mode/fp16", "off"));
		}
		bool on = want == "1" || want == "true" || want == "on";
		if (want == "auto") {
			const String name = RD::get_singleton()->get_device_name().to_lower();
			on = name.contains("v3d") || name.contains("videocore");
		}
		static bool said = false;
		if (!said) {
			said = true;
			print_line(vformat("One mode: explicit FP16 %s (%s)", on ? "on" : "off", want));
		}
		return on;
	}
	// Each lean part can be put back on its own, to time it: GODOT_ONE_WITHOUT="pass,format,prepass".
	static bool part(const char *p_part) {
		return lean() && !OS::get_singleton()->get_environment("GODOT_ONE_WITHOUT").split(",").has(p_part);
	}
};
