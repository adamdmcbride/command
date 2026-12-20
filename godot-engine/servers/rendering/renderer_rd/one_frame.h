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
	static inline RID temporal_target;
	static inline Vector2i temporal_size;
	static inline RID trial_target;
	static inline Vector2i trial_size;

public:
	// The player owns one view. Requests, available alternatives and the
	// paths that actually ran are separate so fallback is observable.
	enum Task : uint32_t {
		LISTS = 1, SHADOW_LOD = 2, SSR = 4, SSIL = 8, SSAO = 16, FOG = 32,
		SUN = 64, RT_SUN = 128, RT_REFLECTIONS = 256, RT_AO = 512, XE_AO = 1024,
		CONTACT = 2048, LEAN = 4096,
	};
	struct Passes {
		RID target;
		uint32_t request = 0, available = 0, used = 0, active = 0, layout = 0;
	};

private:
	static inline RID pass_target;
	static inline uint32_t pass_request = 0;
	static inline uint64_t pass_result = 0;

public:
	static void studio_passes(RID p_target, uint32_t p_request) {
		MutexLock lock(mutex);
		if (!required) return;
		if (p_target != pass_target) pass_result = 0;
		pass_target = p_target;
		pass_request = p_request;
	}
	static uint64_t studio_passes_state() {
		MutexLock lock(mutex);
		return pass_result;
	}
	static Passes begin_passes(RID p_target) {
		if (!required || !p_target.is_valid()) return {};
		MutexLock lock(mutex);
		return pass_target == p_target ? Passes{ p_target, pass_request } : Passes{};
	}
	static void finish_passes(const Passes &p) {
		if (!p.target.is_valid()) return;
		MutexLock lock(mutex);
		if (p.target == pass_target && p.request == pass_request) {
			pass_result = p.available | (uint64_t(p.used) << 16) | (uint64_t(p.active) << 32) | (uint64_t(p.layout) << 48);
		}
	}

	// A trial or measured winner applies to just this render target at this size.
	// Project settings alone cannot route a job to a native encoder.
	static bool route_temporal(RID p_target, Vector2i p_size, bool p_trial) {
		MutexLock lock(mutex);
		if (!required || restricted || !p_target.is_valid()) {
			return false;
		}
		// Probe timestamps cover only warmup. Keep ownership through all timed frames.
		if (p_trial) {
			if (p_size == Vector2i()) {
				if (trial_target != p_target) return false;
				trial_target = RID();
			} else {
				if (trial_target.is_valid()) return false;
				trial_target = p_target;
				trial_size = p_size;
			}
			return true;
		}
		if (p_size == Vector2i()) {
			if (temporal_target == p_target) {
				temporal_target = RID();
			}
			return true;
		}
		temporal_target = p_target;
		temporal_size = p_size;
		return true;
	}

	static bool temporal_allowed(RID p_target, Vector2i p_size, Vector2i p_internal) {
		MutexLock lock(mutex);
		if (!p_target.is_valid() || p_internal != Vector2i(ceilf(p_size.x * 0.67f), ceilf(p_size.y * 0.67f))) {
			return false;
		}
		if (trial_target.is_valid()) {
			return trial_target == p_target && trial_size == p_size;
		}
		return temporal_target == p_target && temporal_size == p_size;
	}

	static inline bool required = false;
	static inline bool restricted = false;

	static void require_mesa() {
		required = true;
		OS::get_singleton()->set_environment("GODOT_ONE_MODE", "auto");
		OS::get_singleton()->set_environment("GODOT_ONE_FRAME", "auto");
	}

	static bool verified(const RD *p_rd) {
		const String id = identity(p_rd);
		if (required) {
#if defined(MACOS_ENABLED)
			return id.begins_with("KosmicKrisp Mesa ");
#elif defined(WINDOWS_ENABLED)
			return id.begins_with("Dozen Mesa ");
#elif defined(__linux__) && defined(__aarch64__)
			return id.begins_with("V3DV Mesa ");
#endif
		}
		return id.contains("Mesa");
	}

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
		return required || enabled;
	}

	static bool tracing() {
		static const bool enabled = requested() && OS::get_singleton()->get_environment("GODOT_ONE_TRACE") == "1";
		return enabled;
	}

	static String identity(const RD *p_rd) {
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
