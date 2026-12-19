#pragma once
#include "core/os/os.h"
#include "core/os/mutex.h"
#include "core/templates/hash_map.h"
#include "servers/rendering/rendering_device.h"

// Identity is bound to the exact Vulkan driver instance, including when
// secondary RDs exist. Never infer the active ICD from loaded libraries.
class OneFrame {
	static inline Mutex mutex;
	static inline HashMap<const void *, String> drivers;

public:
	static void identify(const void *p_driver, const String &p_identity) {
		MutexLock lock(mutex);
		if (p_identity.is_empty()) {
			drivers.erase(p_driver);
		} else {
			drivers.insert(p_driver, p_identity);
		}
	}

	static bool requested() {
		static const bool enabled = OS::get_singleton()->get_environment("GODOT_ONE_FRAME") == "auto";
		return enabled;
	}

	static bool tracing() {
		static const bool enabled = requested() && OS::get_singleton()->get_environment("GODOT_ONE_TRACE") == "1";
		return enabled;
	}

	static String identity(RD *p_rd) {
		if (!p_rd) {
			return String();
		}
		MutexLock lock(mutex);
		if (const String *id = drivers.getptr(p_rd->get_device_driver())) {
			return *id;
		}
		return String();
	}

	String driver;
	const char *reason = "disabled";
	bool tile = false;
	bool post = false;
	bool trace = false;
	uint64_t hdr_roundtrip = 0;

	void choose(bool p_geometry, bool p_readers, bool p_feedback, bool p_native, bool p_sdr, Vector2i p_size, bool p_packed, bool p_scaled_blit, bool p_split_alpha) {
		if (!requested()) {
			return;
		}
		RD *rd = RD::get_singleton();
		trace = tracing();
		driver = identity(rd);
		const String name = rd->get_device_name().to_lower();
		const PackedStringArray without = OS::get_singleton()->get_environment("GODOT_ONE_WITHOUT").split(",");
		// Estimate one write and read from the active HDR format before tone mapping.
		// This is neither measured memory traffic nor a saving on split paths.
		hdr_roundtrip = uint64_t(p_size.x) * p_size.y * (p_packed ? 8 : 16);
		if (driver.is_empty() || !driver.contains("Mesa")) {
			reason = "mesa_vulkan_unverified";
		} else if (!(name.begins_with("apple m") || name.contains("v3d") || name.contains("videocore"))) {
			reason = "unqualified_device";
		} else if (!p_geometry || without.has("pass")) {
			reason = "attachment_or_pass_boundary";
		} else if (p_readers) {
			// The full scaled path can keep the same opaque framebuffer
			// when readers appear. End the list after sky, copy the
			// attachments, then submit transparent geometry separately.
			tile = p_split_alpha && !p_feedback && !p_native && !without.has("reader_sky");
			reason = tile ? "group_sky_before_copy" : "intermediate_reader_or_oit";
		} else if (p_feedback) {
			reason = "feedback_or_motion";
		} else {
			tile = true;
			post = (p_native || p_scaled_blit) && p_sdr && !without.has("subpass");
			reason = post ? (p_native ? "native_tile" : "scaled_tile") : "retain_full_post";
		}
	}
};
