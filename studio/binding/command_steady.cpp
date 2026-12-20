#include "command_steady.h"
#include "command_drawing.h"
#include "adaptive_graph.h"
#include "draw_pacing.h"
#include "command_resolution.h"
#include "../graphics/world/native/ground.h"
#include <godot_cpp/variant/utility_functions.hpp>

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/performance.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

#ifdef MACOS_ENABLED
#include <mach/mach_time.h>
#endif
#ifdef __APPLE__
#include <objc/message.h>
#endif

using namespace godot;

namespace fx {
extern float share; // ../graphics/effects/native/stage.cpp: how many of an effect's particles there are
}
namespace path_light {
extern float share; // command_bsp.cpp: the share of its per-frame budget path-traced lighting spends
extern bool active; // command_bsp.cpp: whether it is running
}

namespace {
// --- what a frame takes (after Command's frame_meter_v1.gd) ---

CommandFrame last;
uint64_t began = 0, scripts_began = 0, drew = 0, ended = 0;
bool measuring = false, compiled_while_drawing = false;
int64_t draw_pipelines = 0;

uint64_t ticks() { return Time::get_singleton()->get_ticks_usec(); }
SceneTree *tree() { return Object::cast_to<SceneTree>(Engine::get_singleton()->get_main_loop()); }

void on_physics() {
	began = began ? began : ticks();
}
void on_process() {
	scripts_began = ticks();
	began = began ? began : scripts_began;
}
void resize_world();
void renew_passes();
void pace_draw();
uint64_t draw_wait_us = 0;
void on_draw() {
	resize_world();
	renew_passes();
	pace_draw();
	drew = ticks();
}

using namespace adaptive;
Graph keeper;
FrameContinuity continuity;
void on_focus_entered() { continuity.focus(true); }
void on_focus_exited() { continuity.focus(false); }
void on_controller_change(int32_t, bool) { continuity.controller_changed(); }
Graph::Match pending_match;
constexpr struct {
	const char *name;
	Kind kind;
	uint32_t active;
} sampling_jobs[] = {
	{ "sun_shadows", SHADOW_DETAIL, Passes::SUN | Passes::RT_SUN },
	{ "reflections", REFLECTIONS, Passes::SSR | Passes::RT_REFLECTIONS },
	{ "indirect_screen_lighting", INDIRECT, Passes::SSIL },
	{ "occlusion", OCCLUSION, Passes::SSAO | Passes::RT_AO | Passes::XE_AO },
	{ "volumetric_fog", VOLUME, Passes::FOG },
};
uint64_t delivered = 0, shared_frames = 0;
bool match_owner(Node *owner, Window *root) {
	return owner && owner->is_inside_tree() && !owner->is_queued_for_deletion() &&
			owner->get_viewport() == root && owner->is_in_group(world_resolution::APPLIED);
}
RenderingDevice *geometry_device = nullptr;
std::array<uint64_t, size_t(PassChoice::Task::Count)> epochs{};
RenderingDevice *pass_device = nullptr;
bool effect_jobs = false;
bool share_layouts = false;
bool native_declined = false;
int temporal_state(Window *root) {
	if (!pass_device || !pass_device->has_method("studio_temporal_state")) return 0;
	const RID target = RenderingServer::get_singleton()->call("viewport_get_render_target", root->get_viewport_rid());
	return pass_device->call("studio_temporal_state", target);
}
uint64_t pass_view = 0;
uint32_t sent_tasks = 0;
int state = 0; // 0: not begun; 1: on; -1: never in this run
const char *idle = "starting";
bool trace_graph = false;
float reported_scale = 1;
int rate_set = 0;
double screen_hz = 60;
bool hold_rate = false;
bool fixed_run = false;
Vector2i last_output;
float size_set = 1;
Viewport::Scaling3DMode mode_set = Viewport::SCALING_3D_MODE_BILINEAR;
double far_set = 0, shadows_set = 1;
bool mirrors_set = true, corners_set = true, fog_reduced = false;
uint64_t masked_air = 0;
uint64_t felt = 0;

// The suns as the game has them, and as they are now. What the game sets meanwhile stays.
struct Sun {
	uint64_t id;
	float reach, reach_set;
	DirectionalLight3D::ShadowMode mode, mode_set;
};
std::vector<Sun> suns;

void shadows_back() {
	for (const Sun &one : suns) {
		if (DirectionalLight3D *sun = Object::cast_to<DirectionalLight3D>(ObjectDB::get_instance(one.id))) {
			if (sun->get_param(Light3D::PARAM_SHADOW_MAX_DISTANCE) == one.reach_set) {
				sun->set_param(Light3D::PARAM_SHADOW_MAX_DISTANCE, one.reach);
			}
			if (sun->get_shadow_mode() == one.mode_set) {
				sun->set_shadow_mode(one.mode);
			}
		}
	}
	suns.clear();
}

void shadows(Node *under, double part) {
	if (Object::cast_to<Viewport>(under) && under != tree()->get_root()) return;
	if (DirectionalLight3D *sun = Object::cast_to<DirectionalLight3D>(under)) {
		Sun one{ sun->get_instance_id(), sun->get_param(Light3D::PARAM_SHADOW_MAX_DISTANCE), 0, sun->get_shadow_mode(), sun->get_shadow_mode() };
		sun->set_param(Light3D::PARAM_SHADOW_MAX_DISTANCE, one.reach * part);
		one.reach_set = sun->get_param(Light3D::PARAM_SHADOW_MAX_DISTANCE);
		if (part < 0.5 && one.mode == DirectionalLight3D::SHADOW_PARALLEL_4_SPLITS) {
			one.mode_set = DirectionalLight3D::SHADOW_PARALLEL_2_SPLITS;
			sun->set_shadow_mode(one.mode_set);
		}
		suns.push_back(one);
	}
	for (int i = 0; i < under->get_child_count(true); i++) {
		shadows(under->get_child(i, true), part);
	}
}

Claims claims(SceneTree *of) {
	auto *root = of->get_root();
	const bool atlas = of->has_group(world_resolution::APPLIED);
	const bool view = atlas && world_resolution::applied_view(root);
	const bool client = fixed_run || view || world_resolution::live_slot(root);
	const bool drawing = world_resolution::drawing_owns(root, client);
	return { atlas, view, client || drawing ||
		root->get_scaling_3d_scale() != size_set || root->get_scaling_3d_mode() != mode_set };
}

// Only adjust the scale and mode we last set. A game's own upscaler wins.
void apply_size(Window *root, bool restoring = false) {
	if (keeper.claimed.owns(SIZE) || (!restoring && (root->get_scaling_3d_scale() != size_set || root->get_scaling_3d_mode() != mode_set))) {
		return;
	}
	const Vector2i output = root->get_size();
	const float size = world_resolution::bounded(output.x, output.y, keeper.lowest(SIZE, 1), keeper.world_floor);
	if (restoring || size != size_set || last_output != output) {
		last_output = output;
		native_declined = false;
		mode_set = CommandDrawing::route(root, size);
		root->set_scaling_3d_mode(mode_set);
		root->set_scaling_3d_scale(size);
		size_set = size;
	}
}

void resize_world() {
	if (state > 0 && !fixed_run) {
		Window *root = tree()->get_root();
		// A new owner may have arrived since the last frame callback.
		if (last_output != root->get_size() && !world_resolution::measuring(root) &&
				!keeper.claimed.owns(SIZE) && !claims(tree()).owns(SIZE)) {
			apply_size(root);
		}
	}
}

void apply(SceneTree *of) {
	Window *root = of->get_root();
	RenderingServer *drawing = RenderingServer::get_singleton();
	const ProjectSettings *settings = ProjectSettings::get_singleton();
	Engine *engine = Engine::get_singleton();

	const int rate = keeper.automatic_60 ? 60 : keeper.rate == 0 ? 0 : int(Math::round(1000 / keeper.rates[keeper.rate]));
	if (!keeper.claimed.view && (keeper.automatic_60 || keeper.rates.size() > 1) && rate != rate_set && engine->get_max_fps() == rate_set) {
		engine->set_max_fps(rate);
		rate_set = rate;
	}
	apply_size(root);
	const double far = keeper.lowest(FAR, 0);
	if (!keeper.claimed.owns(FAR) && far != far_set) {
		const float usual = settings->get_setting("rendering/mesh_lod/lod_change/threshold_pixels");
		if (root->get_mesh_lod_threshold() == (far_set > 0 ? float(far_set) : usual)) {
			root->set_mesh_lod_threshold(far > 0 ? MAX(float(far), usual) : usual);
			far_set = far;
		}
	}
	if (const double part = keeper.lowest(SHADOWS, 1); !keeper.claimed.owns(SHADOWS) && part != shadows_set) {
		const int wide = settings->get_setting("rendering/lights_and_shadows/directional_shadow/size");
		drawing->directional_shadow_atlas_set_size(part < 1 ? MIN(wide, 2048) : wide, settings->get_setting("rendering/lights_and_shadows/directional_shadow/16_bits"));
		shadows_back();
		if (part < 1) {
			shadows(root, part);
		}
		shadows_set = part;
	}
	fx::share = keeper.lowest(EFFECTS, 1);
	path_light::share = float(keeper.lowest(PATH_LIGHT, 1));
	// Current Studio kits schedule screen effects per render target. Only
	// the older kit needs the resource masks and global fog override below.
	if (pass_device) return;
	if (keeper.claimed.view && !fog_reduced && !masked_air) {
		return;
	}
	Ref<Environment> air = root->get_camera_3d() ? root->get_camera_3d()->get_environment() : Ref<Environment>();
	if (air.is_null() && root->get_world_3d().is_valid()) {
		air = root->get_world_3d()->get_environment();
	}
	// The renderer masks these effects without changing the resource. A
	// displaced environment can outlive its camera and be used again.
	const uint64_t current = air.is_valid() ? air->get_instance_id() : 0;
	if (masked_air && (masked_air != current || keeper.claimed.view)) {
		if (masked_air != current) {
			if (auto *old = Object::cast_to<Environment>(ObjectDB::get_instance(masked_air))) {
				if (!mirrors_set && old->is_ssr_enabled()) {
					old->set_ssr_enabled(true);
				}
				if (!corners_set && old->is_ssao_enabled()) {
					old->set_ssao_enabled(true);
				}
			}
		}
		masked_air = 0;
		mirrors_set = corners_set = true;
	}
	// Keep the governor's trial order. Filling absent slots with later steps
	// would reduce other effects earlier. Restore only a global cut we made.
	const bool corners = keeper.lowest(CORNERS, 1) > 0;
	if ((corners && fog_reduced) || (!corners && corners_set && !air.is_null() && air->is_volumetric_fog_enabled())) {
		const int wide = settings->get_setting("rendering/environment/volumetric_fog/volume_size"), deep = settings->get_setting("rendering/environment/volumetric_fog/volume_depth");
		drawing->environment_set_volumetric_fog_volume_size(corners ? wide : wide / 2, corners ? deep : deep / 2);
		fog_reduced = !corners;
	}
	if (keeper.claimed.view || air.is_null()) {
		return;
	}
	if (const bool mirrors = keeper.lowest(MIRRORS, 1) > 0; mirrors != mirrors_set) {
		if (air->is_ssr_enabled()) {
			if (mirrors) {
				air->set_ssr_enabled(true);
			} else {
				drawing->environment_set_ssr(air->get_rid(), false, 64, 0.15, 2, 0.2);
			}
		}
		mirrors_set = mirrors;
	}
	if (corners != corners_set) {
		if (air->is_ssao_enabled()) {
			if (corners) {
				air->set_ssao_enabled(true);
			} else {
				drawing->environment_set_ssao(air->get_rid(), false, 1, 2, 1.5, 0.5, 0.06, 0.98, 0, 0);
			}
		}
		corners_set = corners;
	}
	masked_air = mirrors_set && corners_set ? 0 : current;
}

void send_passes(Window *root, uint32_t tasks) {
	const uint64_t view = root ? root->get_instance_id() : 0;
	if (pass_view == view && sent_tasks == tasks) return;
	RID target;
	if (root) target = RenderingServer::get_singleton()->call("viewport_get_render_target", root->get_viewport_rid());
	pass_device->call("studio_passes", target, tasks);
	pass_view = view;
	sent_tasks = tasks;
}

void renew_passes() {
	if (!pass_device || !sent_tasks) return;
	auto *of = tree();
	auto *root = of ? of->get_root() : nullptr;
	if (!root || pass_view != root->get_instance_id()) {
		send_passes(nullptr, 0);
		return;
	}
	if (pending_match.owner && !match_owner(Object::cast_to<Node>(ObjectDB::get_instance(pending_match.owner)), root)) {
		pending_match = {};
	}
	send_passes(root, keeper.before_draw(sent_tasks, pending_match, claims(of).view, world_resolution::measuring(root)));
}

void publish_passes(Window *root) {
	if (!pass_device) return;
	const GroundDetail detail = root ? keeper.detail() : GroundDetail{};
	// A paused ground can rejoin after missing a change while detached.
	command::CommandGround::set_graph_detail(root ? root->get_instance_id() : 0, detail, !keeper.ground.matches(detail));
	send_passes(root, root ? keeper.requests() : 0);
}

adaptive::DrawPacing pacing;
void pace_draw() {
	draw_wait_us = 0;
#ifdef MACOS_ENABLED
	if (!share_layouts) return;
	auto *of = tree();
	auto *root = of ? of->get_root() : nullptr;
	const bool eligible = root && continuity.ready() && began && scripts_began && !idle && !compiled_while_drawing && !keeper.hot &&
			pending_match.owner && keeper.match == pending_match && Engine::get_singleton()->get_max_fps() == 60 &&
			root->get_scaling_3d_scale() == 1 && !world_resolution::measuring(root) &&
			DisplayServer::get_singleton()->window_can_draw();
	const uint64_t now = ticks();
	const uint32_t delay = pacing.delay(eligible ? pending_match.owner : 0, now - began,
			pending_match.target_ms, last.drawing, last.gpu, last.whole);
	if (!delay) return;
	static const auto base = [] {
		mach_timebase_info_data_t info{};
		mach_timebase_info(&info);
		return info;
	}();
	if (!base.numer || !base.denom) return;
	mach_wait_until(mach_absolute_time() + uint64_t(delay) * 1000 * base.denom / base.numer);
	draw_wait_us = ticks() - now;
#endif
}

void publish_geometry(Window *root) {
	publish_passes(root);
	if (!geometry_device) return;
	for (const auto *choice : keeper.layouts()) {
		const int slot = int(choice->task);
		const uint64_t next = root && choice->active() ? choice->epoch : 0;
		if (epochs[slot] == next) continue;
		const RID view = next ? root->get_viewport_rid() : RID();
		RID target;
		if (next) target = RenderingServer::get_singleton()->call("viewport_get_render_target", view);
		geometry_device->call("studio_geometry", view, target, next, choice->alternate(), choice->measuring(), slot);
		epochs[slot] = next;
		if (trace_graph) UtilityFunctions::print("STUDIO_LAYOUT slot=", slot, " epoch=", next, " ", choice->reason,
				" alternate=", choice->alternate(), " baseline_ms=", choice->baseline_ms, " alternate_ms=", choice->alternate_ms);
	}
}

void submit_frame(SceneTree *of, Steady::Frame frame, bool interrupted = false) {
	const Claims previous = keeper.claimed;
	auto *root = of->get_root();
	const Vector2i output = root->get_size();
	const auto *scene = of->get_current_scene();
	const auto sample = [](PassChoice::Task task) {
		const int slot = int(task);
		return epochs[slot] ? double(geometry_device->call("studio_geometry_time", slot)) : 0.;
	};
	const auto *camera = root->get_camera_3d();
	const Passes passes{ pass_device ? uint64_t(pass_device->call("studio_passes_state")) : 0 };
	Graph::Effects effects{ effect_jobs ? uint64_t(pass_device->call("studio_effects_state")) : 0 };
	if (effects.used(Graph::Effects::NATIVE_SHADOW) || (effects.refused() & Graph::Effects::NATIVE_SHADOW)) {
		effects.shadow_draws = uint64_t(pass_device->call("studio_shadow_state"));
	}
	Ref<Environment> air = camera ? camera->get_environment() : Ref<Environment>();
	if (air.is_null() && root->get_world_3d().is_valid()) air = root->get_world_3d()->get_environment();
	if (pending_match.owner && !match_owner(Object::cast_to<Node>(ObjectDB::get_instance(pending_match.owner)), root)) {
		pending_match = {};
	}
	const auto decision = keeper.submit({ frame, claims(of), output.x, output.y, scene ? scene->get_instance_id() : 0,
			Engine::get_singleton()->get_max_fps(), screen_hz, hold_rate, interrupted || idle != nullptr,
			geometry_device && camera && root->get_scaling_3d_scale() == 1, sample(PassChoice::Task::Geometry), camera ? camera->get_instance_id() : 0,
			pass_device != nullptr, passes, sample(PassChoice::Task::Lighting), air.is_valid() ? air->get_instance_id() : 0,
			geometry_device && camera, pass_device ? command::CommandGround::work(root) : GroundWork{},
			sample(PassChoice::Task::Depth), sample(PassChoice::Task::Post), share_layouts, pending_match,
			sample(PassChoice::Task::Transfer), sample(PassChoice::Task::MetalCopy), effects,
			sample(PassChoice::Task::ShadowOrder), sample(PassChoice::Task::ReflectionHistory),
			sample(PassChoice::Task::FogTransfer), sample(PassChoice::Task::FogMetal),
			sample(PassChoice::Task::Trace), sample(PassChoice::Task::Integrate), sample(PassChoice::Task::Atlas),
			sample(PassChoice::Task::NativeShadow), sample(PassChoice::Task::SsilGather), sample(PassChoice::Task::SsaoGather),
			sample(PassChoice::Task::Sky) }, rate_set);
	idle = nullptr;
	// The renderer already used FSR2 on the refused frame. Retire the
	// grant until the next size decision, only while we still own it.
	if (!keeper.claimed.owns(SIZE) && mode_set == Viewport::SCALING_3D_MODE_METALFX_TEMPORAL &&
			temporal_state(root) < 0) {
		CommandDrawing::release_route(root);
		mode_set = Viewport::SCALING_3D_MODE_FSR2;
		root->set_scaling_3d_mode(mode_set);
		native_declined = true;
	}
	publish_geometry(root);
	if (decision == Graph::Decision::Hold) {
		reported_scale = of->get_root()->get_scaling_3d_scale();
		return;
	}
	if (previous.shadows != keeper.claimed.shadows) {
		shadows_back();
		shadows_set = 1;
	}
	if (keeper.claimed.view) {
		far_set = 0;
	}
	if (keeper.claimed.owns(SIZE)) {
		if (!previous.owns(SIZE) && mode_set == Viewport::SCALING_3D_MODE_METALFX_TEMPORAL) {
			CommandDrawing::release_route(of->get_root());
		}
		size_set = 1;
		mode_set = Viewport::SCALING_3D_MODE_BILINEAR;
	}
	// Reverse unfinished trials only on settings still under Studio control.
	apply(of);
	reported_scale = of->get_root()->get_scaling_3d_scale();
	if (trace_graph) {
		UtilityFunctions::print("STUDIO_GRAPH ", JSON::stringify(CommandDrawing::graph()));
	}
}

// Hot, or saving its battery.
bool strained() {
#ifdef __APPLE__
	const id info = reinterpret_cast<id (*)(Class, SEL)>(objc_msgSend)(objc_getClass("NSProcessInfo"), sel_registerName("processInfo"));
	const long heat = reinterpret_cast<long (*)(id, SEL)>(objc_msgSend)(info, sel_registerName("thermalState"));
	const bool saving = reinterpret_cast<bool (*)(id, SEL)>(objc_msgSend)(info, sel_registerName("isLowPowerModeEnabled"));
	return heat >= 2 || saving;
#else
	return false;
#endif
}

const char *disabled() {
	const OS *os = OS::get_singleton();
	if (DisplayServer::get_singleton()->get_name() == "headless") {
		return "headless";
	}
	if (os->has_environment("COMMAND_JOB")) {
		return "job";
	}
	if (os->has_feature("movie")) {
		return "movie";
	}
	// Comparison runs: every setting stays as the game set it, so two runs differ only in what is being compared.
	if (os->get_environment("COMMAND_GRAPH") == "off") {
		return "measuring";
	}
	return os->has_environment("COMMAND_PORT") && os->get_environment("COMMAND_LIVE") != "1" ? "fixed_step" : nullptr;
}

void begin() {
	const OS *os = OS::get_singleton();
	// Benchmark the actual player without replacing the frame callback or resetting its cap every draw.
	if (os->get_environment("COMMAND_GRAPH") == "throughput") keeper.goal = Graph::Goal::Throughput;
	trace_graph = os->get_environment("GODOT_ONE_TRACE") == "1";
	screen_hz = DisplayServer::get_singleton()->screen_get_refresh_rate();
	if (screen_hz < 24) {
		screen_hz = 60;
	}
	keeper.world_floor = world_resolution::active_floor();
	fixed_run = world_resolution::fixed_root(tree()->get_root());
	hold_rate = world_resolution::hold_rate(world_resolution::pi_vulkan(), fixed_run,
			os->get_environment("COMMAND_PI_TARGET_FPS").utf8().get_data());
	if (hold_rate) {
		UtilityFunctions::print("COMMAND_STEADY pi hold_rate=true fixed_scale=", fixed_run, " max_fps=", Engine::get_singleton()->get_max_fps());
	}
	const auto *settings = ProjectSettings::get_singleton();
	share_layouts = settings->get_setting("command/steady/share_layouts", false);
	if (!fixed_run && !hold_rate && bool(CommandDrawing::device_graph().get("mesa_vulkan", false))) {
		auto *rd = RenderingServer::get_singleton()->get_rendering_device();
		if (rd && rd->has_method("studio_passes") && rd->has_method("studio_passes_state")) pass_device = rd;
		effect_jobs = pass_device && pass_device->has_method("studio_effects_state");
		if (rd && rd->has_method("studio_geometry") && rd->has_method("studio_geometry_time") &&
				(!settings->has_setting("command/steady/gpu_time") || bool(settings->get_setting("command/steady/gpu_time")))) geometry_device = rd;
	}
	command_measure();
}

void keep() {
	if (state < 0) {
		return;
	}
	if (state == 0 && (idle = disabled())) {
		state = -1;
		return;
	}
	SceneTree *of = tree();
	if (of == nullptr || of->get_root() == nullptr || of->get_root()->get_camera_3d() == nullptr) {
		idle = "no_camera";
		return;
	}
	if (!DisplayServer::get_singleton()->window_can_draw()) { // covered by others
		idle = "hidden";
		return;
	}
	// The next complete frame reconciles after any pause, including calibration.
	if (world_resolution::measuring(of->get_root())) {
		idle = "calibration";
		return;
	}
	// A replacement can claim size before the previous root meter stops.
	const bool stopped = of->get_root()->has_meta("_command_root_meter_stopped");
	if (stopped) {
		of->get_root()->remove_meta("_command_root_meter_stopped");
	}
	if (state == 0) {
		begin();
		state = 1;
		idle = "starting";
		return;
	}
	if (!continuity.focused) {
		idle = "unfocused";
		return;
	}
	if (stopped || idle) {
		command_measure(); // Honors gpu_time and connects signals only once.
	}
	if (ended > felt + 2000000) {
		felt = ended;
		keeper.hot = strained();
	}
	keeper.offer_path_light(path_light::active);
	path_light::share = float(keeper.lowest(PATH_LIGHT, 1));
	Steady::Frame frame;
	frame.at = ended / 1e6;
	frame.whole = last.whole;
	frame.cpu = last.cpu();
	frame.gpu = last.gpu;
	if (compiled_while_drawing) {
		frame.game_cpu_during_compile = last.physics + last.scripts;
	}
	const bool interrupted = continuity.resume();
	submit_frame(of, frame, stopped || interrupted);
}
} // namespace

// Called by the active client during process, before this frame's draw.
// Nil leaves the client's own meter in charge. An empty dictionary means
// Studio owns timing but no completed sample is safe to use this tick.
Variant CommandDrawing::match_frame(Node *owner, double target_ms, int64_t revision) {
	return match_tasks(owner, target_ms, revision, Dictionary());
}

Variant CommandDrawing::match_tasks(Node *owner, double target_ms, int64_t revision, const Dictionary &allowed) {
	if (!share_layouts || !pass_device || !std::isfinite(target_ms) || target_ms <= 0 || revision < 0) return {};
	auto *scene = tree();
	auto *root = scene ? scene->get_root() : nullptr;
	if (!root || !match_owner(owner, root)) return {};
	Dictionary result;
	if (world_resolution::measuring(root) || !root->get_camera_3d()) return result;
	Graph::Match request{ owner->get_instance_id(), target_ms, uint64_t(revision) };
	for (const auto &job : sampling_jobs) {
		const Variant grant = allowed.get(job.name, false);
		if (grant.get_type() == Variant::BOOL && bool(grant)) request.sampling |= Passes::flag(job.kind);
	}
	if (pending_match.owner && pending_match.owner != request.owner) return result;
	pending_match = request;
	if (idle || !continuity.ready() || keeper.match != request || delivered == keeper.calls || keeper.last == Graph::Decision::Reconcile) return result;
	delivered = keeper.calls;
	++shared_frames;
	result["frame"] = last.whole;
	result["script"] = last.physics + last.scripts;
	result["render"] = last.drawing;
	result["cpu"] = last.cpu();
	result["gpu"] = last.gpu;
	result["sampling_trial"] = keeper.sampling_trial();
	return result;
}

Dictionary CommandDrawing::graph() {
	Dictionary out;
	out["state"] = idle ? idle : "active";
	out["calls"] = keeper.calls;
	out["adjustments"] = keeper.adjustments;
	const Dictionary jobs = device_graph();
	if (!jobs.is_empty()) {
		out["render"] = jobs;
		if (bool(jobs.get("mesa_vulkan", false))) out["mode"] = "one";
	}
	if (idle) {
		return out;
	}
	const auto *renderer = RenderingServer::get_singleton();
	out["driver"] = renderer->get_current_rendering_driver_name();
	out["method"] = renderer->get_current_rendering_method();
	out["decision"] = keeper.last == Graph::Decision::Reconcile ? "reconcile" :
			keeper.last == Graph::Decision::Adjust ? "adjust" : "hold";
	out["target_ms"] = UtilityFunctions::snappedf(keeper.rates[keeper.rate], 0.01);
	out["max_fps"] = rate_set;
	out["automatic_60"] = keeper.automatic_60;
	out["throughput"] = keeper.goal == Graph::Goal::Throughput;
	out["external_view"] = keeper.claimed.view;
	out["match_timing"] = keeper.match.owner != 0;
	out["shared_frames"] = shared_frames;
	out["draw_offset_us"] = int64_t(pacing.offset);
	out["draw_wait_us"] = int64_t(draw_wait_us);
	out["external_shadows"] = keeper.claimed.shadows;
	out["external_scale"] = keeper.claimed.owns(SIZE);
	out["scale"] = reported_scale;
	const auto &choice = keeper.geometry;
	const bool split_default = keeper.passes.offers_tile();
	const auto decision = [&](const PassChoice &trial) -> const char * {
		if (!geometry_device) return "unavailable";
		if (&trial == &choice && split_default && trial.settled() && std::string_view(trial.reason) != "frame_regression") {
			return trial.alternate() ? "faster_tile" : "keep_split";
		}
		return trial.reason;
	};
	Dictionary geometry;
	geometry["decision"] = decision(choice);
	geometry["comparing"] = choice.measuring();
	geometry["requested"] = choice.alternate() ? (split_default ? "tile" : "split") : "default";
	geometry["comparisons"] = choice.comparisons;
	geometry["budget_stops"] = choice.budget_stops;
	geometry["tile_ms"] = split_default ? choice.alternate_ms : choice.baseline_ms;
	geometry["split_ms"] = split_default ? choice.baseline_ms : choice.alternate_ms;
	if (pass_device) {
		geometry["grass_vertices"] = keeper.ground.grass_vertices;
		geometry["wave_vertices"] = keeper.ground.wave_vertices;
		geometry["mixed_detail"] = keeper.ground.mixed;
		geometry["grass_lod"] = keeper.ground.applied.grass;
		geometry["wave_grid_scale"] = keeper.ground.applied.coarse_water ? 0.5 : 1.0;
	}
	out["geometry"] = geometry;
	if (pass_device && keeper.passes.data) {
		const auto &lights = keeper.lighting;
		const uint32_t active = keeper.passes.active(), used = keeper.passes.used();
		Dictionary paths;
		auto sampling = [&](uint32_t flag) { return !(active & flag) ? "off" : used & flag ? "half" : "full"; };
		paths["core"] = active & Passes::LEAN ? "lean" : "full";
		paths["opaque"] = active & Passes::TILE ? "tile" : "split";
		paths["depth"] = active & Passes::DEPTH ? "prepass" : used & Passes::DEPTH ? "combined" : "no_prepass";
		paths["tonemap"] = active & Passes::SUBPASS ? "subpass" : "separate";
		paths["lighting"] = !(active & Passes::LISTS) ? "inactive" : used & Passes::LISTS ? "object_lists" : "clusters";
		paths["light_comparisons"] = lights.comparisons;
		paths["light_decision"] = geometry_device ? lights.reason : "unavailable";
		paths["light_comparing"] = lights.measuring();
		paths["light_budget_stops"] = lights.budget_stops;
		paths["clusters_ms"] = lights.baseline_ms;
		paths["object_lists_ms"] = lights.alternate_ms;
		paths["can_compare_lights"] = bool(geometry_device && (keeper.passes.available() & Passes::LISTS));
		paths["sun_shadows"] = active & Passes::RT_SUN ? "traced" : !(active & Passes::SUN) ? "inactive" :
				used & Passes::SHADOW_LOD ? "raster_coarse_casters" : "raster";
		paths["contact_shadows"] = bool(active & Passes::CONTACT);
		paths["reflections"] = active & Passes::RT_REFLECTIONS ? "traced" : sampling(Passes::SSR);
		paths["indirect_screen_lighting"] = sampling(Passes::SSIL);
		paths["occlusion"] = active & Passes::RT_AO ? "traced" : active & Passes::XE_AO ? "xegtao" : sampling(Passes::SSAO);
		paths["volumetric_fog"] = !(active & Passes::FOG) ? "off" : used & Passes::FOG ? "reduced_grid" : "full";
		out["passes"] = paths;

		// Paths are observations from the last root draw. A request can
		// differ for one frame or be refused as attachments change.
		Dictionary tasks;
		auto costs = [&](Dictionary &info, const PassChoice &trial) {
			info["decision"] = decision(trial);
			info["budget_stops"] = trial.budget_stops;
			info["comparing"] = trial.measuring();
			info["comparisons"] = trial.comparisons;
			info["baseline_view_ms"] = trial.baseline_ms;
			info["alternate_view_ms"] = trial.alternate_ms;
			info["baseline_frame_ms"] = trial.baseline_frame_ms;
			info["alternate_frame_ms"] = trial.alternate_frame_ms;
		};
		auto job = [&](const char *name, uint32_t flag = 0, const PassChoice *choice = nullptr) {
			Dictionary info;
			info["technique"] = paths[name];
			info["provider"] = "studio_vulkan";
			if (choice) {
				info["eligible"] = bool(geometry_device && (keeper.passes.available() & flag));
				info["alternate_used"] = bool(used & flag);
				costs(info, *choice);
			}
			tasks[name] = info;
		};
		job("opaque", Passes::TILE, &keeper.geometry);
		job("depth", Passes::DEPTH, &keeper.depth);
		job("tonemap", Passes::SUBPASS, &keeper.post);
		if (active & Passes::LISTS) {
			job("lighting", Passes::LISTS, &keeper.lighting);
			// The shader always runs on Vulkan. Only a successful mask
			// upload moves light assignment from the GPU to the CPU.
			Dictionary lights_task = tasks["lighting"];
			lights_task["assignment_provider"] = used & Passes::LISTS ? "native_cpu" : "studio_vulkan";
		}
		// Report the last accepted draw independently from the trial decision.
		using Effects = Graph::Effects;
		auto effect = [&](const char *name, uint32_t flag, const PassChoice &choice, const char *original,
				const char *alternate, const char *provider) {
			if (!keeper.effects.offered(flag)) return;
			const bool taken = keeper.effects.used(flag);
			const bool blocked = keeper.blocked_effects & flag;
			Dictionary info;
			costs(info, choice);
			info["eligible"] = bool(geometry_device && !blocked);
			info["alternate_used"] = taken;
			info["encoded_frames"] = choice.encoded;
			info["fallback"] = bool(keeper.effects.refused() & flag);
			info["technique"] = taken ? alternate : original;
			info["provider"] = flag == Effects::ORDER ? "native_cpu" : taken ? provider : "studio_vulkan";
			if (blocked) info["decision"] = "refused";
			tasks[name] = info;
		};
		effect("sky", Effects::SKY, keeper.sky, "separate", "with_opaque", "studio_vulkan");
		effect("ssil_gather", Effects::SSIL_GATHER, keeper.ssil_gather, "generic", "fixed_pairs", "studio_vulkan");
		effect("ssao_gather", Effects::SSAO_GATHER, keeper.ssao_gather, "generic", "fixed_pairs", "studio_vulkan");
		effect("shadow_order", Effects::ORDER, keeper.shadow_order, "sort", "cached_permutation", "native_cpu");
		effect("reflection_history", Effects::HISTORY, keeper.reflection_history, "sanitize", "sanitize", "metal");
		effect("reflection_trace", Effects::TRACE, keeper.trace, "hierarchical_ssr", "hierarchical_ssr", "metal");
		effect("fog_integration", Effects::INTEGRATE, keeper.integration, "integrate", "integrate", "metal");
		effect("shadow_raster", Effects::ATLAS, keeper.atlas, "per_cascade", "single_atlas", "studio_vulkan");
		if (keeper.effects.offered(Effects::NATIVE_SHADOW)) {
			const bool taken = keeper.effects.used(Effects::NATIVE_SHADOW);
			const bool blocked = keeper.blocked_effects & Effects::NATIVE_SHADOW;
			Dictionary raster, trial;
			if (tasks.has("shadow_raster")) raster = tasks["shadow_raster"];
			else raster["technique"] = "per_cascade";
			costs(trial, keeper.native_shadow);
			trial["eligible"] = bool(geometry_device && !blocked);
			trial["encoded_frames"] = keeper.native_shadow.encoded;
			trial["alternate_used"] = taken;
			trial["direct_draws"] = keeper.effects.direct();
			trial["fallback_draws"] = keeper.effects.fallback();
			trial["fallback"] = keeper.effects.fallback() != 0;
			trial["refused"] = bool(keeper.effects.refused() & Effects::NATIVE_SHADOW);
			if (blocked) trial["decision"] = "refused";
#ifdef MACOS_ENABLED
			const char *backend = "metal";
#else
			const char *backend = "d3d12";
#endif
			trial["candidate"] = backend;
			raster["provider"] = keeper.effects.mixed() ? "mixed" : taken ? backend : "studio_vulkan";
			raster["native_trial"] = trial;
			tasks["shadow_raster"] = raster;
		}
		if (keeper.effects.offered(Effects::VOLUME_COPY)) {
			const bool metal = keeper.effects.used(Effects::VOLUME_METAL);
			const bool copied = keeper.effects.used(Effects::VOLUME_COPY);
			Dictionary info, portable, native;
			costs(portable, keeper.fog_transfer);
			costs(native, keeper.fog_metal);
			const auto available = [&](uint32_t flag) {
				return geometry_device && keeper.effects.offered(flag) && !(keeper.blocked_effects & flag);
			};
			portable["eligible"] = available(Effects::VOLUME_COPY);
			native["eligible"] = available(Effects::VOLUME_METAL);
			portable["encoded_frames"] = keeper.fog_transfer.encoded;
			native["encoded_frames"] = keeper.fog_metal.encoded;
			if (keeper.blocked_effects & Effects::VOLUME_COPY) portable["decision"] = "refused";
			if (keeper.blocked_effects & Effects::VOLUME_METAL) native["decision"] = "refused";
			info["technique"] = metal ? "blit" : copied ? "transfer" : "shader";
			info["provider"] = metal ? "metal" : "studio_vulkan";
			info["fallback"] = bool(keeper.effects.refused() & (Effects::VOLUME_COPY | Effects::VOLUME_METAL));
			info["transfer_trial"] = portable;
			info["metal_trial"] = native;
			tasks["fog_history"] = info;
		}
		if (keeper.passes.data & Passes::SCREEN) {
			const auto flags = keeper.passes.data;
			Dictionary info;
			info["technique"] = flags & Passes::METAL ? "blit" : flags & Passes::TRANSFER ? "transfer" : "shader";
			info["provider"] = flags & Passes::METAL ? "metal" : "studio_vulkan";
			info["fallback"] = bool(flags & Passes::DECLINED);
			info["transfer_eligible"] = bool(geometry_device && (flags & Passes::CAN_TRANSFER) && !keeper.transfer_blocked);
			info["metal_eligible"] = bool(geometry_device && (flags & Passes::CAN_METAL) && !keeper.transfer_blocked && !keeper.metal_blocked);
			info["comparing"] = keeper.transfer.measuring() || keeper.metal_copy.measuring();
			info["transfer_comparisons"] = keeper.transfer.comparisons;
			info["metal_comparisons"] = keeper.metal_copy.comparisons;
			info["transfer_decision"] = keeper.transfer_blocked ? "refused" : keeper.transfer.reason;
			info["metal_decision"] = keeper.metal_blocked ? "refused" : keeper.metal_copy.reason;
			info["shader_view_ms"] = keeper.transfer.baseline_ms;
			info["transfer_view_ms"] = keeper.transfer.alternate_ms;
			info["portable_view_ms"] = keeper.metal_copy.baseline_ms;
			info["metal_view_ms"] = keeper.metal_copy.alternate_ms;
			tasks["screen_copy"] = info;
		}
		for (const auto &stage : sampling_jobs) {
			if (!(active & stage.active)) continue;
			job(stage.name);
			const uint32_t flag = Passes::flag(stage.kind);
			Dictionary info = tasks[stage.name];
			info["delegated"] = bool(keeper.match.sampling & flag);
			info["eligible"] = !keeper.reserved(stage.kind) && bool(keeper.passes.available() & flag);
			info["comparing"] = keeper.testing(stage.kind);
			info["reduced"] = bool(used & flag);
		}
		if (!keeper.claimed.owns(SIZE) && reported_scale < 1) {
			Dictionary upscale;
			const bool native = mode_set == Viewport::SCALING_3D_MODE_METALFX_TEMPORAL;
			const bool taken = native && temporal_state(tree()->get_root()) > 0;
			upscale["provider"] = native ? (taken ? "metalfx" : "pending") : "studio_vulkan";
			upscale["fallback"] = native_declined;
			upscale["technique"] = native ? "metalfx_temporal" : mode_set == Viewport::SCALING_3D_MODE_FSR2 ? "fsr2" :
					mode_set == CommandDrawing::SGSR ? "sgsr1" :
					mode_set == Viewport::SCALING_3D_MODE_FSR ? "fsr1" : "linear";
			tasks["upscale"] = upscale;
		}
		out["tasks"] = tasks;
	}
	out["requested_upscale"] = keeper.claimed.owns(SIZE) ? "external" :
			mode_set == Viewport::SCALING_3D_MODE_METALFX_TEMPORAL ? "metalfx_temporal" :
			mode_set == Viewport::SCALING_3D_MODE_FSR2 ? "fsr2" :
			mode_set == CommandDrawing::SGSR ? "sgsr1" :
			mode_set == Viewport::SCALING_3D_MODE_FSR ? "fsr1" : reported_scale < 1 ? "linear" : "off";
	Dictionary cuts;
	static constexpr const char *names[] = { "lod_pixels", "scale", "shadows", "reflections", "particles", "occlusion",
		"shadow_lod_multiplier", "ssr_scale", "ssil_scale", "ssao_scale", "fog_grid_scale", "grass_lod", "wave_grid_scale",
		"path_light_share" };
	static_assert(std::size(names) == PATH_LIGHT + 1, "a name for every kind of step");
	for (size_t i = 0; i < keeper.steps.size(); ++i) {
		if (keeper.steps[i].down) {
			const auto &step = keeper.ladder[i];
			cuts[names[step.kind]] = step.to;
		}
	}
	out["requests"] = cuts;
	return out;
}

// A calibration that borrowed Steady's scale must not turn it into a
// permanent dispatcher decision. Recompute the clamp for the current window.
bool world_resolution::restore_steady(Viewport *view, Viewport::Scaling3DMode mode, float scale) {
	if (state <= 0 || keeper.claimed.owns(SIZE) || mode != mode_set || scale != size_set ||
			!view->is_inside_tree() || view != view->get_tree()->get_root()) {
		return false;
	}
	apply_size(view->get_tree()->get_root(), true);
	return true;
}

// Pipelines needed while drawing. Mesh loading and background specialization can run alongside an ordinary frame.
int64_t command_draw_pipelines() {
	Performance *of = Performance::get_singleton();
	return int64_t(of->get_monitor(Performance::PIPELINE_COMPILATIONS_DRAW)) + int64_t(of->get_monitor(Performance::PIPELINE_COMPILATIONS_CANVAS));
}

void command_measure() {
	SceneTree *of = tree();
	if (of == nullptr) {
		return;
	}
	// The graphics chip's own time per frame is asked for with a timestamp query around each pass. On a Raspberry Pi's (V3D) driver those are
	// jobs the processor waits for, so `ces build pi` turns them off (command/steady/gpu_time=false): the governor then goes by frame times.
	const ProjectSettings *settings = ProjectSettings::get_singleton();
	if (!settings->has_setting("command/steady/gpu_time") || bool(settings->get_setting("command/steady/gpu_time"))) {
		RenderingServer::get_singleton()->viewport_set_measure_render_time(of->get_root()->get_viewport_rid(), true);
	}
	if (!measuring) {
		measuring = true;
		// Godot owns the SDL event queue. A reconnect can involve device
		// setup even if there was no change to the active viewport.
		Input::get_singleton()->connect("joy_connection_changed", callable_mp_static(&on_controller_change));
		if (!Engine::get_singleton()->is_embedded_in_editor()) {
			auto *root = of->get_root();
			root->connect("focus_entered", callable_mp_static(&on_focus_entered));
			root->connect("focus_exited", callable_mp_static(&on_focus_exited));
			continuity.focus(root->has_focus());
		}
		draw_pipelines = command_draw_pipelines();
		of->connect("physics_frame", callable_mp_static(&on_physics));
		of->connect("process_frame", callable_mp_static(&on_process));
		RenderingServer::get_singleton()->connect("frame_pre_draw", callable_mp_static(&on_draw));
	}
}

void command_frame() {
	const uint64_t end = ticks();
	if (measuring) {
		const bool drawn = drew > 0 && began > 0 && ended > 0; // (a window that is covered is not)
		const int64_t total = command_draw_pipelines();
		compiled_while_drawing = total > draw_pipelines;
		draw_pipelines = total;
		if (drawn) {
			const RenderingServer *drawing = RenderingServer::get_singleton();
			const RID root = tree()->get_root()->get_viewport_rid();
			last.whole = (end - ended) / 1000.0;
			last.physics = (scripts_began - began) / 1000.0;
			// The full interval still includes all waiting and any overshoot.
			last.scripts = (drew - scripts_began - draw_wait_us) / 1000.0;
			last.drawing = drawing->viewport_get_measured_render_time_cpu(root) + drawing->get_frame_setup_time_cpu();
			last.gpu = MAX(0.0, drawing->viewport_get_measured_render_time_gpu(root));
		}
		began = drew = 0;
		ended = end;
		if (!drawn && state > 0) idle = "no_draw";
		else keep();
	} else {
		keep();
	}
	pending_match = {};
	if (idle && (pass_view || std::any_of(epochs.begin(), epochs.end(), [](uint64_t value) { return value != 0; }))) {
		keeper.reset_layouts(end / 1e6);
		publish_geometry(nullptr);
	}
}

const CommandFrame &command_last_frame() {
	return last;
}
