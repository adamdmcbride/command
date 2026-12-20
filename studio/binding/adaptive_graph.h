#pragma once
#include "steady.h"
#include "geometry_choice.h"
#include "ground_work.h"
#include "world_resolution.h"
#include <cstdint>

namespace adaptive {
// Latch brief interruptions even when focus returns between two draws.
// Only the next drawable, focused frame can consume a pending restart.
struct FrameContinuity {
	bool focused = true, interrupted = false;
	void focus(bool value) {
		if (value != focused) interrupted = true;
		focused = value;
	}
	void controller_changed() { interrupted = true; }
	bool ready() const { return focused && !interrupted; }
	bool resume() {
		if (!focused || !interrupted) return false;
		interrupted = false;
		return true;
	}
};

enum Kind { FAR, SIZE, SHADOWS, MIRRORS, EFFECTS, CORNERS, SHADOW_DETAIL, REFLECTIONS, INDIRECT, OCCLUSION, VOLUME, GRASS, WAVES, PATH_LIGHT };

// OneFrame::Task in the Studio kit. Separate what was available from
// what the renderer actually encoded, including authored half-size passes.
struct Passes {
	enum : uint32_t {
		LISTS = 1, SHADOW_LOD = 2, SSR = 4, SSIL = 8, SSAO = 16, FOG = 32,
		SUN = 64, RT_SUN = 128, RT_REFLECTIONS = 256, RT_AO = 512, XE_AO = 1024,
		CONTACT = 2048, LEAN = 4096, DEPTH = 8192, SUBPASS = 16384, TILE = 32768,
		SAMPLING = SHADOW_LOD | SSR | SSIL | SSAO | FOG,
	};
	// Upper layout bits from OneFrame::Copy. Older kits offer neither path.
	enum : uint64_t {
		OFFER_TILE = 1ULL << 52, SCREEN = 1ULL << 57, CAN_TRANSFER = 1ULL << 58, CAN_METAL = 1ULL << 59,
		TRANSFER = 1ULL << 60, METAL = 1ULL << 61, DECLINED = 1ULL << 62,
	};
	uint64_t data = 0;
	bool offers_tile() const { return data & OFFER_TILE; }
	uint32_t available() const { return data & 0xffff; }
	uint32_t used() const { return (data >> 16) & 0xffff; }
	uint32_t active() const { return (data >> 32) & 0xffff; }
	uint32_t layout() const { return (data >> 48) & 15; }
	uint32_t authored_half() const { return (data >> 52) & (SSR | SSIL | SSAO); }
	static uint32_t flag(Kind kind) {
		switch (kind) {
			case SHADOW_DETAIL: return SHADOW_LOD;
			case REFLECTIONS: return SSR;
			case INDIRECT: return SSIL;
			case OCCLUSION: return SSAO;
			case VOLUME: return FOG;
			default: return 0;
		}
	}
};

// The global atlas and the active viewport can belong to different scenes.
struct Claims {
	bool shadows = false;
	bool view = false;
	bool size = false;

	bool owns(Kind kind) const {
		switch (kind) {
			case SHADOWS: return shadows;
			case SHADOW_DETAIL: return shadows || view;
			case SIZE: return size || view;
			case FAR:
			case MIRRORS:
			case REFLECTIONS:
			case INDIRECT:
			case OCCLUSION:
			case VOLUME:
			case GRASS:
			case WAVES:
			case CORNERS: return view;
			case EFFECTS: return false; // Studio's own particle pools
			case PATH_LIGHT: return false; // Studio's own path-traced lighting (CommandBsp)
		}
		return false;
	}
};

struct Graph : Steady {
	// The native benchmark owns pacing and quality. It exercises the same
	// renderer, capability checks and provider measurements as a live game.
	enum class Goal { Steady, Throughput };
	Goal goal;
	world_resolution::Floor world_floor = world_resolution::Floor::Standard;
	enum class Upscale { NativeSize, Linear, Fsr1, Fsr2, MetalFX, Sgsr1 };

	// The ladder owns resolution. A timed provider may replace the standard
	// filter only at the scale and output where the dispatcher compared it.
	// The standard filter is SGSR 1 where the engine has it (one pass, 1.65 ms
	// against FSR 1's 3.20 ms EASU pass at 1080p on the Iris), else FSR 1.
	static Upscale upscale(float scale, bool full_core, bool same_output,
			bool metalfx, std::string_view winner, bool sgsr = false) {
		if (scale >= 1) return Upscale::NativeSize;
		if (!full_core) return Upscale::Linear;
		if (same_output && scale == 0.67f) {
			if (winner == "metalfx_temporal" && metalfx) return Upscale::MetalFX;
			if (winner == "fsr2") return Upscale::Fsr2;
			if (winner == "fsr1") return Upscale::Fsr1; // SGSR 1 failed here, or the owner approved FSR 1 over it
		}
		return sgsr ? Upscale::Sgsr1 : Upscale::Fsr1;
	}

	struct Trial {
		int64_t taken = 0, refused = 0, samples = 0;
		static constexpr int frames = 30;

		// Rank the cost of the whole rendered viewport before subtracting
		// the common work or accounting for the provider's transfer.
		static double viewport_p95(std::vector<double> &times) {
			if (times.size() != frames || !std::all_of(times.begin(), times.end(),
					[](double ms) { return ms > 0 && std::isfinite(ms); })) return -1;
			std::sort(times.begin(), times.end());
			return times[frames - 1 - frames / 20]; // nearest rank
		}

		// Handoff probes run during settling. Count encoded frames only
		// after settling, but keep every refusal since the trial began.
		bool completed(const Trial &start, int64_t settled_taken, double handoff_ms, double gpu_ms) const {
			return settled_taken >= start.taken && taken - settled_taken == frames &&
					refused == start.refused && samples >= start.samples + 3 &&
					std::isfinite(handoff_ms) && handoff_ms >= 0 && std::isfinite(gpu_ms) && gpu_ms > handoff_ms;
		}
	};

	// The match renews this once per draw. A revision changes when the
	// client applies a setting that could skew a paired GPU comparison.
	struct Match {
		uint64_t owner = 0;
		double target_ms = 0;
		uint64_t revision = 0;
		uint32_t sampling = 0;
		bool operator==(const Match &) const = default;
	};
	Match match;
	// A grant is renewed before the draw, while submit runs afterwards.
	// Never let the last frame's override leak into the next owner's draw.
	uint32_t before_draw(uint32_t sent, const Match &next, bool client, bool measuring) const {
		if (measuring) return 0;
		if (!client && !match.owner && !next.owner) return sent;
		if (!client || !match.owner || match != next) return 0;
		const uint32_t allowed = next.sampling & Passes::SAMPLING;
		return sent & (allowed | (allowed << 16));
	}
	bool sampling_trial() const {
		return transfer.measuring() || metal_copy.measuring() ||
				(testing_quality() && (testing(SHADOW_DETAIL) || testing(REFLECTIONS) ||
						testing(INDIRECT) || testing(OCCLUSION) || testing(VOLUME)));
	}
	// Only the per-view sampling methods can be lent back. The atlas,
	// world scale and whether each effect is on remain the client's.
	bool reserved(Kind kind) const {
		return claimed.owns(kind) && !(match.sampling & Passes::flag(kind));
	}
	// OneFrame offers, completed alternatives and explicit refusals for
	// this root only. A kit without the new method leaves all bits clear.
	struct Effects {
		enum : uint32_t { ORDER = 1, HISTORY = 2, VOLUME_COPY = 4, VOLUME_METAL = 8,
			TRACE = 16, INTEGRATE = 32, ATLAS = 64, NATIVE_SHADOW = 128,
			// The renderer preserves the original offered, used and refused bytes.
			SSIL_GATHER = 1u << 24, SSAO_GATHER = 1u << 25, SKY = 1u << 26,
			MASK = 255 | SSIL_GATHER | SSAO_GATHER | SKY };
		uint64_t state = 0;
		uint64_t shadow_draws = 0;
		uint32_t direct() const { return uint32_t(shadow_draws); }
		uint32_t fallback() const { return uint32_t(shadow_draws >> 32); }
		bool mixed() const { return direct() && fallback(); }
		bool offered(uint32_t flag) const { return state & flag; }
		bool used(uint32_t flag) const { return state & (uint64_t(flag) << 8); }
		uint32_t refused() const { return (state >> 16) & MASK; }
	};
	struct Input {
		Frame timing;
		Claims owners;
		int width, height;
		uint64_t scene;
		int max_fps;
		double screen_hz;
		bool hold_rate, interrupted;
		bool compare_geometry = false;
		double geometry_ms = 0;
		uint64_t camera = 0;
		bool studio = false;
		Passes passes;
		double lighting_ms = 0;
		uint64_t environment = 0;
		bool compare_lighting = false;
		GroundWork ground;
		double depth_ms = 0, post_ms = 0;
		bool share_layouts = false;
		Match match{};
		double transfer_ms = 0, metal_copy_ms = 0;
		Effects effects{};
		double order_ms = 0, history_ms = 0, volume_ms = 0, metal_volume_ms = 0;
		double trace_ms = 0, integration_ms = 0, atlas_ms = 0, shadow_ms = 0, ssil_ms = 0, ssao_ms = 0, sky_ms = 0;
	};
	PassChoice geometry, lighting, depth, post, transfer, metal_copy;
	PassChoice shadow_order, reflection_history, fog_transfer, fog_metal;
	PassChoice trace, integration, atlas, native_shadow, ssil_gather, ssao_gather, sky;
	Effects effects;
	uint32_t blocked_effects = 0;
	bool metal_blocked = false, transfer_blocked = false;
	double next_copy = 0;
	double resume_layouts = 0;
	auto layouts() {
		return std::array<PassChoice *, size_t(PassChoice::Task::Count)>{
			// Try the high-cost indirect lighting pass first. The task IDs
			// stay in ABI order independently of the order of comparisons.
			&ssil_gather, &geometry, &lighting, &depth, &post, &sky, &atlas,
			&transfer, &metal_copy,
			&shadow_order, &reflection_history, &fog_transfer, &fog_metal, &trace, &integration, &native_shadow, &ssao_gather
		};
	}
	void reset_layouts(double at) {
		for (auto *choice : layouts()) choice->reset(at);
	}
	Passes passes;
	GroundWork ground;
	GroundDetail detail() const { return { int(lowest(GRASS, 0)), lowest(WAVES, 1) < 1 }; }
	bool automatic_60 = false;
	uint32_t requests() const {
		uint32_t result = 0;
		for (size_t i = 0; i < steps.size(); ++i) {
			const uint32_t flag = Passes::flag(ladder[i].kind);
			if (!steps[i].available || !(flag & passes.available())) continue;
			if (steps[i].down) result |= flag;
			else if (flag & passes.authored_half()) result |= flag << 16;
		}
		return result;
	}
	enum class Decision { Hold, Reconcile, Adjust };
	uint64_t calls = 0, adjustments = 0;
	Decision last = Decision::Hold;

	// Preview and exported games both submit a completed frame here. Never
	// credit work done under a previous owner, scene, cap or calibration.
	Decision submit(const Input &in, int &observed_cap) {
		++calls;
		const double at = in.timing.at;
		const bool new_scene = scene != in.scene;
		const bool handoff = claimed.view != in.owners.view;
		const bool new_view = new_scene || camera != in.camera || environment != in.environment;
		const bool new_lights = passes.layout() != in.passes.layout() ||
				((passes.available() ^ in.passes.available()) & Passes::LISTS);
		const bool new_copy = (passes.data ^ in.passes.data) & (Passes::SCREEN | Passes::CAN_TRANSFER | Passes::CAN_METAL);
		const bool reversed = passes.offers_tile() != in.passes.offers_tile();
		const bool new_effects = (effects.state ^ in.effects.state) & Effects::MASK;
		const uint32_t sampling_change = (passes.used() ^ in.passes.used()) & Passes::SAMPLING;
		// A previously selected path may be revoked while another job owns
		// the timestamps. Never join samples from both sides of a fallback.
		const bool lost_provider = in.effects.refused() || (in.passes.data & Passes::DECLINED) ||
				in.geometry_ms < 0 || in.lighting_ms < 0 || in.depth_ms < 0 || in.post_ms < 0 ||
				in.transfer_ms < 0 || in.metal_copy_ms < 0 || in.order_ms < 0 || in.history_ms < 0 ||
				in.volume_ms < 0 || in.metal_volume_ms < 0 || in.trace_ms < 0 ||
				in.integration_ms < 0 || in.atlas_ms < 0 || in.shadow_ms < 0 || in.ssil_ms < 0 || in.ssao_ms < 0 || in.sky_ms < 0;
		const bool shape_changed = lost_provider || sampling_change || new_effects || new_copy || new_lights || reversed || ((passes.available() ^ in.passes.available()) &
				(Passes::TILE | Passes::SUBPASS | Passes::DEPTH));
		const bool new_policy = isolate_steps != in.studio;
		const bool valid = in.studio && in.share_layouts && in.owners.view && !in.hold_rate &&
				in.match.owner && in.match.target_ms > 0 && std::isfinite(in.match.target_ms);
		Match incoming = valid ? in.match : Match{};
		incoming.sampling &= Passes::SAMPLING;
		const bool new_owner = match.owner != incoming.owner;
		const uint32_t permissions_changed = match.sampling ^ incoming.sampling;
		const bool match_changed = match != incoming;
		match = incoming;
		const auto requested = detail();
		const bool lost_ground = (requested.grass && !in.ground.has_grass()) ||
				(requested.coarse_water && !in.ground.wave_vertices);
		ground = in.ground;
		const uint32_t previous = requests();
		const bool lost_pass = ((previous | (previous >> 16)) & 0xffff & ~in.passes.available()) ||
				(lowest(SHADOWS, 1) < 1 && in.studio && !(in.passes.available() & Passes::SUN));
		const uint32_t defaults_changed = passes.authored_half() ^ in.passes.authored_half();
		const uint32_t gained = in.passes.available() & ~passes.available();
		isolate_steps = in.studio;
		if (new_view || new_owner || in.width != output_width || in.height != output_height) {
			metal_blocked = transfer_blocked = false;
			blocked_effects = 0;
			next_copy = 0;
		} else {
			blocked_effects |= in.effects.refused();
		}
		effects = in.effects;
		if (in.passes.data & Passes::DECLINED) {
			// A refused handoff already used a portable copy on this frame.
			// If the transfer itself failed, only the shader remains safe.
			if (metal_copy.alternate()) metal_blocked = true;
			if (!(in.passes.data & Passes::TRANSFER)) transfer_blocked = true;
		}
		passes = in.passes;
		const bool reset = sync(in.owners, in.width, in.height, at,
				in.interrupted || new_scene || in.max_fps != observed_cap || new_policy || match_changed || lost_pass || lost_ground ||
				(in.studio && (new_view || defaults_changed)));
		const bool throughput = goal == Goal::Throughput;
		if (in.studio) {
			// Studio's automatic budget stays at 60 even on a 120 Hz panel.
			// A client cap, fixed run or match always takes precedence.
			if (calls == 1 || new_policy || handoff || match_changed || in.max_fps != observed_cap) {
				if (handoff && claimed.view) loaned_60 = automatic_60 && in.max_fps == observed_cap;
				if (in.max_fps != observed_cap) loaned_60 = false;
				automatic_60 = !throughput && !in.hold_rate && !claimed.view && (!in.max_fps ||
						(handoff && loaned_60 && in.max_fps == 60));
				if (!claimed.view) loaned_60 = false;
				observed_cap = in.max_fps;
				world_resolution::rates(*this, in.screen_hz, automatic_60 ? 60 : observed_cap, throughput || in.hold_rate || claimed.view);
				if (match.owner) {
					// Game already used the current window's display. The
					// screen sampled at startup can belong to another monitor.
					rates.front() = observed_cap > 0 ? std::max(match.target_ms, 1000.0 / observed_cap) : match.target_ms;
				}
			}
		} else if (calls == 1 || new_policy) {
			automatic_60 = false;
			observed_cap = in.max_fps;
			world_resolution::rates(*this, in.screen_hz, observed_cap, in.hold_rate || claimed.view);
		} else if (handoff) {
			handoff_rate(observed_cap, in.max_fps, in.screen_hz, in.hold_rate);
		} else {
			sync_rate(observed_cap, in.max_fps, in.screen_hz, in.hold_rate, at);
		}
		if (new_scene) {
			scene = in.scene;
			forget(at + 3); // allow loading to finish
		}
		if (reset || shape_changed || new_view) pressure = {};
		if (reset || new_view) {
			camera = in.camera;
			environment = in.environment;
			reset_layouts(at);
		} else if (shape_changed) {
			// A changing workload cannot certify a faster technique.
			if (sampling_change & Passes::FOG) {
				fog_transfer.reset(at);
				fog_metal.reset(at);
				integration.reset(at);
			}
			if (sampling_change & (Passes::SSR | Passes::SSIL)) {
				reflection_history.reset(at);
				trace.reset(at);
			}
			if (sampling_change & Passes::SSIL) ssil_gather.reset(at);
			if (sampling_change & Passes::SSAO) ssao_gather.reset(at);
			if (sampling_change & Passes::SHADOW_LOD) {
				shadow_order.reset(at);
				atlas.reset(at);
				native_shadow.reset(at);
			}
			for (auto *choice : layouts()) {
				if (choice->measuring() || (reversed && choice == &geometry) || (new_lights && choice == &lighting) ||
						(new_copy && (choice == &transfer || choice == &metal_copy))) choice->reset(at);
			}
		}
		if (in.studio) {
			for (size_t i = 0; i < steps.size(); ++i) {
				const Kind kind = ladder[i].kind;
				if (kind == GRASS || kind == WAVES) {
					const bool available = !claimed.view && (kind == GRASS ? ground.has_grass() : ground.wave_vertices > 0);
					if (new_view || !available) steps[i] = Step{ kind, false };
					steps[i].available = available;
					continue;
				}
				const uint32_t flag = kind == SHADOWS ? uint32_t(Passes::SUN) : Passes::flag(kind);
				if (!flag) continue;
				if (reserved(kind) || !(passes.available() & flag)) {
					steps[i] = Step{ kind, ladder[i].cpu };
					steps[i].available = false;
				} else {
					if (kind != SHADOWS && (new_view || handoff || new_owner || ((gained | defaults_changed | permissions_changed) & flag))) {
						steps[i] = Step{ kind, ladder[i].cpu };
						steps[i].down = (passes.authored_half() & flag) != 0;
					}
					steps[i].available = true;
				}
			}
		}
		if (reset) {
			return last = Decision::Reconcile;
		}
		const bool applied = ground.matches(requested);
		const bool shared = in.studio && in.share_layouts && claimed.view;
		const bool compare = applied && (!claimed.owns(SIZE) || shared) && !in.hold_rate && !hot;
		// The device reports valid alternatives for the actual attachments.
		// Keep every other selected layout fixed through both timing pairs.
		const uint32_t available = in.studio ? passes.available() : uint32_t(Passes::TILE);
		auto choices = layouts();
		// Protect every slot after a hitch, including a delayed GPU result.
		// Continue observing selected layouts and reacting to frame pressure.
		const bool measuring = std::any_of(choices.begin(), choices.end(), [](auto *c) { return c->measuring(); });
		double budget = rates[rate];
		if (compare && in.studio) {
			// Freeze the ceiling for both orders, so a slower alternative
			// cannot train the detector to accept its own stalls.
			if (!measuring) pressure.observe(in.timing);
			// A modest, sustained miss must not starve a cheaper path.
			// Live draws retain the original hitch threshold and quality
			// controller. Only the fixed-workload probe may go beyond it.
			const double ceiling = throughput ? pressure.ceiling : std::min({ pressure.ceiling, budget * 1.15, 50.0 });
			budget = std::max(budget, ceiling);
		} else {
			pressure = {};
		}
		const bool hitch = PassChoice::spike(in.timing, throughput ? budget : rates[rate]);
		if (hitch || in.timing.game_cpu_during_compile >= 0) {
			resume_layouts = at + 0.5;
			if (!throughput || measuring) pressure = {};
		}
		bool busy = at < resume_layouts || testing_quality() || measuring;
		for (auto *choice : choices) {
			const bool copy = choice == &transfer || choice == &metal_copy;
			const int stops = choice->budget_stops, completed = choice->comparisons;
			const auto measure = [&](bool enabled, double ms) {
				choice->observe(in.timing, hitch && !throughput ? rates[rate] : budget, ms, compare && enabled,
						!busy && (!copy || at >= next_copy), throughput);
				busy |= choice->measuring();
			};
			const auto test = [&](uint64_t flag, bool enabled, double ms) {
				const uint64_t offers = available | (passes.data & (Passes::CAN_TRANSFER | Passes::CAN_METAL));
				measure(enabled && (offers & flag), ms);
			};
			const auto effect = [&](uint32_t flag, double ms, bool enabled = true) {
				if (effects.used(flag)) ++choice->encoded;
				const bool replaced = flag == Effects::VOLUME_COPY && (effects.used(Effects::VOLUME_METAL) ||
						(effects.refused() & Effects::VOLUME_METAL));
				const bool refused = choice->alternate() && !replaced && !effects.used(flag);
				measure(in.studio && in.compare_lighting && enabled && effects.offered(flag) && !(blocked_effects & flag),
						refused ? -1 : ms);
			};
			switch (choice->task) {
				case PassChoice::Task::Geometry: {
					const bool need_tile = passes.offers_tile() && geometry.alternate();
					const bool encoded = passes.active() & passes.used() & Passes::TILE;
					test(Passes::TILE, in.compare_geometry, need_tile && !encoded ? -1 : in.geometry_ms);
					break;
				}
				case PassChoice::Task::Lighting: test(Passes::LISTS, in.compare_lighting, in.lighting_ms); break;
				case PassChoice::Task::Depth: test(Passes::DEPTH, in.compare_geometry, in.depth_ms); break;
				case PassChoice::Task::Post: test(Passes::SUBPASS, in.compare_geometry, in.post_ms); break;
				case PassChoice::Task::Transfer:
					test(Passes::CAN_TRANSFER, in.studio && in.compare_geometry && !transfer_blocked && (passes.data & Passes::SCREEN),
							transfer.alternate() && !(passes.data & (Passes::TRANSFER | Passes::METAL)) ? -1 : in.transfer_ms);
					break;
				case PassChoice::Task::MetalCopy:
					// Hold the faster portable implementation fixed for both native pairs.
					test(Passes::CAN_METAL, transfer.settled() && !metal_blocked,
							metal_copy.alternate() && !(passes.data & Passes::METAL) ? -1 : in.metal_copy_ms);
					break;
				case PassChoice::Task::ShadowOrder: effect(Effects::ORDER, in.order_ms); break;
				case PassChoice::Task::ReflectionHistory: effect(Effects::HISTORY, in.history_ms); break;
				case PassChoice::Task::FogTransfer: effect(Effects::VOLUME_COPY, in.volume_ms); break;
				case PassChoice::Task::FogMetal:
					effect(Effects::VOLUME_METAL, in.metal_volume_ms, fog_transfer.settled());
					break;
				case PassChoice::Task::Trace: effect(Effects::TRACE, in.trace_ms); break;
				case PassChoice::Task::Integrate: effect(Effects::INTEGRATE, in.integration_ms); break;
				case PassChoice::Task::Atlas: effect(Effects::ATLAS, in.atlas_ms); break;
				case PassChoice::Task::NativeShadow:
					// Keep the winning pass layout fixed for both native pairs.
					effect(Effects::NATIVE_SHADOW, in.shadow_ms,
							!effects.offered(Effects::ATLAS) || (blocked_effects & Effects::ATLAS) || atlas.settled());
					break;
				case PassChoice::Task::SsilGather: effect(Effects::SSIL_GATHER, in.ssil_ms); break;
				case PassChoice::Task::SsaoGather: effect(Effects::SSAO_GATHER, in.ssao_ms); break;
				case PassChoice::Task::Sky: effect(Effects::SKY, in.sky_ms); break;
				case PassChoice::Task::Count: break;
			}
			// An effects revision must invalidate winners, but it shouldn't
			// restart both comparisons every few seconds in the same match.
			if (copy && (choice->budget_stops != stops || (choice->comparisons != completed &&
					(choice == &metal_copy || metal_blocked || !(passes.data & Passes::CAN_METAL))))) {
				next_copy = at + 60;
			}
		}
		if (throughput) return last = Decision::Hold;
		// Keep measuring frame pressure throughout. Quality and pacing
		// changes take precedence and invalidate the comparison.
		const uint32_t reduced = requests() & 0xffff;
		const bool ground_trial = testing(GRASS) || testing(WAVES);
		if (frame(in.timing, (!ground_trial || applied) && (passes.used() & reduced) == reduced)) {
			for (auto *choice : layouts()) choice->pause(at);
			++adjustments;
			return last = Decision::Adjust;
		}
		return last = Decision::Hold;
	}

	static constexpr struct {
		Kind kind;
		bool cpu;
		double to;
	} ladder[] = {
		{ GRASS, false, 1 },
		// Path-traced lighting: the share of its per-frame budget. Less only makes changes in light settle slower.
		{ PATH_LIGHT, false, 0.5 },
		{ SHADOW_DETAIL, false, 2 },
		{ REFLECTIONS, false, 0.5 },
		{ INDIRECT, false, 0.5 },
		{ OCCLUSION, false, 0.5 },
		{ VOLUME, false, 0.75 },
		{ WAVES, false, 0.5 },
		{ FAR, false, 3 },
		{ PATH_LIGHT, false, 0.25 },
		{ GRASS, false, 2 },
		{ SIZE, false, 0.85 },
		{ SHADOWS, true, 0.7 },
		{ SIZE, false, 0.77 },
		{ MIRRORS, false, 0 },
		{ SIZE, false, 0.67 },
		{ EFFECTS, true, 0.5 },
		{ CORNERS, false, 0 },
		{ SIZE, false, 0.59 },
		{ SHADOWS, true, 0.4 },
		{ SIZE, false, 0.5 },
	};

	explicit Graph(Goal objective = Goal::Steady) : goal(objective) {
		lighting.task = PassChoice::Task::Lighting;
		depth.task = PassChoice::Task::Depth;
		post.task = PassChoice::Task::Post;
		transfer.task = PassChoice::Task::Transfer;
		metal_copy.task = PassChoice::Task::MetalCopy;
		shadow_order.task = PassChoice::Task::ShadowOrder;
		reflection_history.task = PassChoice::Task::ReflectionHistory;
		fog_transfer.task = PassChoice::Task::FogTransfer;
		fog_metal.task = PassChoice::Task::FogMetal;
		trace.task = PassChoice::Task::Trace;
		integration.task = PassChoice::Task::Integrate;
		atlas.task = PassChoice::Task::Atlas;
		native_shadow.task = PassChoice::Task::NativeShadow;
		ssil_gather.task = PassChoice::Task::SsilGather;
		ssao_gather.task = PassChoice::Task::SsaoGather;
		sky.task = PassChoice::Task::Sky;
		for (const auto &one : ladder) {
			steps.push_back({ one.kind, one.cpu });
			if (Passes::flag(one.kind) || one.kind == GRASS || one.kind == WAVES || one.kind == PATH_LIGHT) steps.back().available = false;
		}
	}

	// Whether path-traced lighting is running: its steps are offered only then, and lose what they proved when it stops.
	bool path_light = false;
	void offer_path_light(bool on) {
		if (on == path_light) return;
		path_light = on;
		for (size_t i = 0; i < steps.size(); ++i) {
			if (ladder[i].kind != PATH_LIGHT) continue;
			steps[i] = Step{ PATH_LIGHT, false };
			steps[i].available = on;
		}
	}

	double lowest(Kind kind, double usual) const {
		for (size_t i = 0; i < steps.size(); ++i) {
			if (ladder[i].kind == kind && steps[i].down) {
				usual = ladder[i].to;
			}
		}
		return usual;
	}

	Claims claimed;

	// A temporary native cap can have the same value as a manual limit.
	// Preserve its place in the automatic list unless the client changed it.
	void handoff_rate(int &observed, int current, double screen, bool hold) {
		if (claimed.view) {
			borrowed_rate = observed == current ? rate : 0;
		}
		const bool resume = !claimed.view && borrowed_rate && current == observed;
		observed = current;
		world_resolution::rates(*this, screen, resume ? 0 : current, hold || claimed.view);
		if (resume && borrowed_rate < rates.size()) {
			rate = borrowed_rate;
		}
		if (!claimed.view) {
			borrowed_rate = 0;
		}
	}

	void sync_rate(int &observed, int current, double screen, bool hold, double at) {
		if (current != observed) {
			borrowed_rate = 0;
			world_resolution::sync_cap(*this, observed, current, screen, hold || claimed.view, at);
		}
	}

	// Reconcile before sampling or applying. Equal numeric settings do not
	// imply that the previous writer still owns them.
	bool sync(Claims next, int width, int height, double at, bool interrupted = false) {
		const bool resized = width != output_width || height != output_height;
		const bool changed = claimed.shadows != next.shadows || claimed.view != next.view ||
				claimed.owns(SIZE) != next.owns(SIZE);
		claimed = next;
		if (!resized && !changed && !interrupted) {
			return false;
		}
		output_width = width;
		output_height = height;
		cancel_trial(at);
		float previous = 1;
		const float floor = world_resolution::floor_scale(width, height, world_floor);
		for (size_t i = 0; i < steps.size(); ++i) {
			const auto &one = ladder[i];
			if (reserved(one.kind) || (!isolate_steps && (Passes::flag(one.kind) || one.kind == GRASS || one.kind == WAVES)) ||
					(isolate_steps && (one.kind == MIRRORS || one.kind == CORNERS))) {
				steps[i] = Step{ one.kind, one.cpu };
				steps[i].available = false;
			} else if (one.kind == PATH_LIGHT) {
				steps[i].available = path_light;
			} else if (one.kind == SIZE) {
				// Keep a proven request across a temporary clamp, but never
				// try two reductions that produce the same output.
				const float scale = std::max(floor, float(one.to));
				steps[i].available = scale < previous;
				previous = scale;
			} else {
				steps[i].available = true;
			}
		}
		return true;
	}

private:
	struct Pressure {
		double base = 0, ceiling = 0;
		int samples = 0;

		void observe(const Frame &frame) {
			const double peak = std::max({ frame.whole, frame.cpu, frame.gpu });
			if (!(frame.whole > 0 && frame.gpu > 0 && frame.cpu > 0 && peak < 500) ||
					frame.game_cpu_during_compile >= 0) {
				*this = {};
				return;
			}
			if (!samples || std::abs(peak - base) > .2 * base) *this = { peak, 0, 1 };
			else if (samples < 12) {
				base += (peak - base) / ++samples;
				if (samples == 12) ceiling = base * 1.2;
			}
		}
	} pressure;
	uint64_t scene = 0;
	uint64_t camera = 0;
	uint64_t environment = 0;
	int output_width = -1, output_height = -1;
	size_t borrowed_rate = 0;
	bool loaned_60 = false;
};
} // namespace adaptive
