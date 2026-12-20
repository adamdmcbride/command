#include "command_drawing.h"
#include "command_resolution.h"
#include "upscale_jobs.h"
#include "driver_caps.h"
#include <godot_cpp/variant/callable_method_pointer.hpp>

#include "../../dispatcher/include/dispatcher.h"

#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <iterator>

using namespace godot;

namespace {
// The order the ways are timed in; the first is ours.
const struct { const char *name; Viewport::Scaling3DMode mode; float scale; } WAYS[] = {
	{ "off", Viewport::SCALING_3D_MODE_BILINEAR, 1.0f },
	{ "fsr1", Viewport::SCALING_3D_MODE_FSR, 0.67f },
	{ "sgsr1", CommandDrawing::SGSR, 0.67f },
	{ "fsr2", Viewport::SCALING_3D_MODE_FSR2, 0.67f },
	{ "metalfx_temporal", Viewport::SCALING_3D_MODE_METALFX_TEMPORAL, 0.67f },
};
constexpr int MANY = std::size(WAYS), SETTLED = 20;
const char *KEPT = "user://drawing.txt";

RenderingDevice *device() {
	auto *server = RenderingServer::get_singleton();
	if (server->get_current_rendering_driver_name() != "vulkan") return nullptr;
	auto *rd = server->get_rendering_device();
	return rd && rd->has_method("native_jobs_get") ? rd : nullptr;
}

bool offered(const Dictionary &jobs) {
	return bool(jobs.get("mesa_vulkan", false)) && bool(jobs.get("metalfx_available", false));
}

std::string kit_line() {
	const String path = OS::get_singleton()->get_environment("COMMAND_MESA_GRAPH_CAPS");
	if (!path.is_absolute_path() || !path.begins_with("/")) return {};
	auto input = FileAccess::open(path, FileAccess::READ);
	if (input.is_null() || input->get_length() > 4096) return {};
	const auto bytes = input->get_buffer(4097);
	if (bytes.is_empty()) return {};
	return std::string(reinterpret_cast<const char *>(bytes.ptr()), bytes.size());
}

adaptive::DriverCaps driver_caps(Vector2i size, const Dictionary &jobs) {
	using RD = RenderingDevice;
	auto *server = RenderingServer::get_singleton();
	auto *rd = server->get_rendering_device();
	if (!rd) return {};
	const bool one = jobs.get("mesa_vulkan", false);
	const uint64_t slots = rd->limit_get(RD::LIMIT_MAX_TEXTURES_PER_SHADER_STAGE);
	String core = OS::get_singleton()->get_environment("GODOT_ONE_MODE");
	if (one && core.is_empty()) core = ProjectSettings::get_singleton()->get_setting("rendering/one_mode/core", "auto");
	const bool lean = core == "lean" || (core == "auto" && slots < 48);
	// Only standalone, pre-One players need a method check. The signed One
	// player requires the clustered path, whose lean targets lack storage.
	const bool writable = !lean && (one || server->get_current_rendering_method() == "forward_plus");
	adaptive::DriverCaps caps{slots, rd->limit_get(RD::LIMIT_MAX_COMPUTE_WORKGROUP_INVOCATIONS) >= 64,
			writable && rd->texture_is_format_supported_for_usage(RD::DATA_FORMAT_R16G16B16A16_SFLOAT, RD::TEXTURE_USAGE_STORAGE_BIT),
			!lean && CommandDrawing::has_sgsr(), offered(jobs)};
	caps.raster_sgsr = !one && !writable && !lean;
	if (one && size.x > 0 && size.y > 0) {
		static const std::string line = kit_line();
		if (!line.empty()) {
			const String key = vformat("%s | %s | %dx%d", server->get_video_adapter_name(), jobs.get("driver", ""), size.x, size.y);
			caps.restrict_to(line, key.utf8().get_data());
		}
	}
	return caps;
}

RID target_of(Viewport *view) {
	return RenderingServer::get_singleton()->call("viewport_get_render_target", view->get_viewport_rid());
}

bool temporal(RID target, Vector2i size, bool trial = false) {
	auto *rd = device();
	return rd && rd->has_method("studio_route_temporal") && bool(rd->call("studio_route_temporal", target, size, trial));
}

Dictionary receipt() {
	return CommandDrawing::device_graph().get("metalfx_temporal", Dictionary());
}

adaptive::Graph::Trial counters(const Dictionary &job) {
	return { job.get("taken_frames", 0), job.get("refused_frames", 0), job.get("samples", 0) };
}

// Track only live decisions that this viewport has not superseded. The requested
// scale survives a temporary clamp when a window becomes smaller.
using world_resolution::DRAWING_SCALE;
using world_resolution::DRAWING_TRIAL;
void resized(int64_t id) {
	auto *view = Object::cast_to<Viewport>(ObjectDB::get_instance(id));
	if (!view || !view->has_meta(DRAWING_SCALE) || !world_resolution::drawing_owns(view, world_resolution::client_size(view))) {
		return;
	}
	Vector3 state = view->get_meta(DRAWING_SCALE);
	const Vector2i output = world_resolution::output(view);
	state.y = world_resolution::bounded(output.x, output.y, state.x, world_resolution::active_floor());
	view->set_meta(DRAWING_SCALE, state);
	if (view->get_scaling_3d_scale() != state.y) {
		view->set_scaling_3d_scale(state.y);
	}
}

void configure(Viewport *view, Viewport::Scaling3DMode mode, float requested) {
	const Vector2i output = world_resolution::output(view);
	const float applied = world_resolution::bounded(output.x, output.y, requested, world_resolution::active_floor());
	if (view->has_meta(DRAWING_SCALE)) {
		view->remove_meta(DRAWING_SCALE);
	}
	view->set_scaling_3d_mode(mode);
	view->set_scaling_3d_scale(applied);
	if (requested < 1) {
		view->set_meta(DRAWING_SCALE, Vector3(requested, applied, mode));
		const Callable callback = callable_mp_static(&resized).bind(int64_t(view->get_instance_id()));
		if (!view->is_connected("size_changed", callback)) {
			view->connect("size_changed", callback);
		}
	}
}

} // namespace

bool CommandDrawing::has_sgsr() {
	static const bool has = [] {
		ClassDBSingleton *classes = ClassDBSingleton::get_singleton();
		return classes->class_has_integer_constant("Viewport", "SCALING_3D_MODE_SGSR") &&
				classes->class_get_integer_constant("Viewport", "SCALING_3D_MODE_SGSR") == int64_t(SGSR);
	}();
	return has;
}

Dictionary CommandDrawing::device_graph() {
	auto *rd = device();
	return rd ? Dictionary(rd->call("native_jobs_get")) : Dictionary();
}

Dictionary CommandDrawing::capabilities(Vector2i size) {
	Dictionary result;
	const auto jobs = device_graph();
	if (!bool(jobs.get("mesa_vulkan", false))) return result;
	const auto caps = driver_caps(size, jobs);
	result["has"] = String::utf8(caps.tokens().c_str());
	result["storage_passes"] = caps.full();
	result["kit_filtered"] = caps.filtered;
	result["driver"] = jobs.get("driver", "");
	return result;
}

void CommandDrawing::identify(Vector2i size) {
	RenderingServer *drawing = RenderingServer::get_singleton();
	const String driver = drawing->get_current_rendering_driver_name(), method = drawing->get_current_rendering_method();
	const Dictionary engine = Engine::get_singleton()->get_version_info();
	const Dictionary jobs = device_graph();
	const String core_name = OS::get_singleton()->get_environment("GODOT_ONE_MODE");
	const String identity = String(jobs.get("driver", "")).replace("\"", "'");
	const String machine = vformat("studio-graph-v3-p95 | %s | %s | %s | %s | %s | %s | %s", String(drawing->get_video_adapter_name()).replace("\"", "'"),
			driver, method, core_name, OS::get_singleton()->get_version(), engine.get("hash", ""), identity);
	const String version = ProjectSettings::get_singleton()->get_setting("application/config/version", "");
	const String tokens = String::utf8(driver_caps(size, jobs).tokens().c_str());
	say(vformat("machine key=\"%s | %s | %s | %dx%d\" api=%s has=%s", machine, version.replace("\"", "'").replace("\n", " "),
			tokens, size.x, size.y, driver, tokens));
}

CommandDrawing::CommandDrawing() {
	core = dispatcher_new();
	String kept;
	if (FileAccess::file_exists(KEPT)) {
		kept = FileAccess::get_file_as_string(KEPT);
		const String header = kept.get_slice("\n", 0);
		if (header.begins_with("output ")) {
			calibrated = Vector2i(header.get_slice(" ", 1).to_int(), header.get_slice(" ", 2).to_int());
			kept = kept.substr(header.length() + 1);
		} else {
			kept = "";
		}
	}
	identify(calibrated);
	const String wrong = say(adaptive::upscale_jobs);
	if (!wrong.is_empty()) {
		UtilityFunctions::push_warning(wrong);
	}
	if (!kept.is_empty() && say(kept).begins_with("changed:")) calibrated = Vector2i();
}

CommandDrawing::~CommandDrawing() {
	finish(false);
	dispatcher_free(core);
}

String CommandDrawing::say(const String &lines) {
	return String::utf8(dispatcher_say(core, lines.utf8().get_data()));
}

String CommandDrawing::decided() {
	const PackedStringArray lines = say("decide").split("\n", false);
	for (int i = 0; i < lines.size(); i++) {
		if (lines[i].begins_with("error:")) return "off";
		if (lines[i].begins_with("use upscale ")) {
			return lines[i].get_slice(" ", 2);
		}
	}
	return "off";
}

bool CommandDrawing::put(Viewport *to, int which) {
	if (WAYS[which].mode == SGSR && !has_sgsr()) return false;
	if (!native_trial && WAYS[which].mode == Viewport::SCALING_3D_MODE_METALFX_TEMPORAL) {
		if (!offered(device_graph()) || !temporal(target_of(to), world_resolution::output(to))) return false;
	}
	configure(to, WAYS[which].mode, WAYS[which].scale);
	applied_way = which;
	return true;
}

void CommandDrawing::release_route(Viewport *view) {
	if (device()) temporal(target_of(view), Vector2i());
}

Viewport::Scaling3DMode CommandDrawing::route(Viewport *view, float scale) {
	using Graph = adaptive::Graph;
	const Vector2i output = world_resolution::output(view);
	if (scale >= 1) {
		release_route(view);
		return Viewport::SCALING_3D_MODE_BILINEAR;
	}
	const bool full = driver_caps(output, device_graph()).full();
	String winner;
	bool eligible = false;
	if (full && scale == 0.67f && FileAccess::file_exists(KEPT)) {
		Ref<CommandDrawing> policy;
		policy.instantiate();
		if (policy->calibrated == output) {
			// Full size is outside the current budget. Compare the scaled paths.
			policy->say(adaptive::scaled_jobs);
			if (has_sgsr()) policy->say(adaptive::native_sgsr_today);
			winner = policy->decided();
			eligible = winner == "metalfx_temporal" && offered(device_graph());
		}
	}
	const auto choice = Graph::upscale(scale, full, !winner.is_empty(), eligible, winner.utf8().get_data(), has_sgsr());
	if (device()) {
		const bool grant = choice == Graph::Upscale::MetalFX;
		if (!temporal(target_of(view), grant ? output : Vector2i()) && grant) return Viewport::SCALING_3D_MODE_FSR;
	}
	switch (choice) {
		case Graph::Upscale::MetalFX: return Viewport::SCALING_3D_MODE_METALFX_TEMPORAL;
		case Graph::Upscale::Fsr2: return Viewport::SCALING_3D_MODE_FSR2;
		case Graph::Upscale::Sgsr1: return SGSR;
		case Graph::Upscale::Fsr1: return Viewport::SCALING_3D_MODE_FSR;
		default: return Viewport::SCALING_3D_MODE_BILINEAR;
	}
}

void CommandDrawing::settle(Viewport *to) {
	if (!to || world_resolution::measuring(to) || world_resolution::client_size(to)) {
		return;
	}
	if (calibrated != world_resolution::output(to)) return;
	const String name = decided();
	for (int i = 1; to && i < MANY; i++) {
		if (name == WAYS[i].name) {
			put(to, i);
		}
	}
}

void CommandDrawing::save() {
	if (const Ref<FileAccess> file = FileAccess::open(KEPT, FileAccess::WRITE); file.is_valid()) {
		file->store_string(vformat("output %d %d\n", calibrated.x, calibrated.y) + say("keep"));
	}
}

void CommandDrawing::end_native() {
	if (!native_trial) return;
	if (auto *rd = device()) rd->call("native_jobs_set_measured", false);
	temporal(measuring_target, Vector2i(), true);
	say("ran upscale metalfx_temporal");
	native_trial = false;
}

// Only the original calibrator can release its timer and restore its view.
void CommandDrawing::finish(bool completed) {
	if (way < 0) {
		return;
	}
	const auto &last = WAYS[applied_way];
	if (native_trial) {
		end_native();
		save();
	}
	auto *view = Object::cast_to<Viewport>(ObjectDB::get_instance(target));
	way = -1;
	target = 0;
	if (!completed) {
		costs.clear();
		measurement_status = "calibration interrupted";
	}
	if (!view || int64_t(view->get_meta(DRAWING_TRIAL, 0)) != trial) {
		return;
	}
	view->remove_meta(DRAWING_TRIAL);
	if (view->has_meta(DRAWING_SCALE)) {
		view->remove_meta(DRAWING_SCALE);
	}
	// A new client may already be measuring the same viewport.
	if (view->has_meta("_command_size_measurement") || world_resolution::applied_view(view)) {
		return;
	}
	RenderingServer::get_singleton()->viewport_set_measure_render_time(view->get_viewport_rid(), false);
	if (view->is_inside_tree() && view == view->get_tree()->get_root()) {
		view->set_meta("_command_root_meter_stopped", true);
	}
	if (world_resolution::live_slot(view) || world_resolution::fixed_root(view)) {
		return;
	}
	const Vector2i output = world_resolution::output(view);
	if (completed || (view->get_scaling_3d_mode() == last.mode &&
			view->get_scaling_3d_scale() == world_resolution::bounded(output.x, output.y, last.scale, world_resolution::active_floor()))) {
		if (was_settled || !world_resolution::restore_steady(view, mode, scale)) {
			configure(view, mode, scale);
		}
	}
}

bool CommandDrawing::measure(Viewport *to) {
	RenderingServer *drawing = RenderingServer::get_singleton();
	if (way < 0) {
		costs.clear();
		measurement_status = "calibration skipped";
		note = "";
		transfers.clear();
		handoff_ms = 0;
	}
	if (!to || drawing->get_current_rendering_method() == "dummy" || world_resolution::client_size(to)) {
		finish(false);
		return false;
	}
	const Vector2i output = world_resolution::output(to);
	if (way < 0) {
		if (to->has_meta(DRAWING_TRIAL)) {
			return false;
		}
		target = to->get_instance_id();
		trial = int64_t(get_instance_id());
		output_at_start = output;
		if (calibrated != output) {
			identify(output);
			calibrated = output;
		}
		to->set_meta(DRAWING_TRIAL, trial);
		mode = to->get_scaling_3d_mode();
		scale = to->get_scaling_3d_scale();
		was_settled = world_resolution::drawing_owns(to, false);
		if (was_settled) {
			const Vector3 state = to->get_meta(DRAWING_SCALE);
			scale = state.x;
		}
		drawing->viewport_set_measure_render_time(to->get_viewport_rid(), true);
		way = 0;
		waited = 0;
		times.clear();
		measurement_status = nullptr;
		put(to, way);
		return true;
	}
	// Keep no samples from a resized or externally overridden trial.
	if (to->get_instance_id() != target || int64_t(to->get_meta(DRAWING_TRIAL, 0)) != trial || output_at_start != output ||
			to->get_scaling_3d_mode() != WAYS[way].mode || to->get_scaling_3d_scale() != WAYS[way].scale) {
		finish(false);
		return false;
	}
	++waited;
	if (native_trial && waited <= SETTLED) {
		const Dictionary job = receipt();
		const auto now = counters(job);
		if (waited == SETTLED) settled_taken = now.taken;
		if (now.samples > last_sample && double(job.get("handoff_ms", -1.0)) >= 0) {
			last_sample = now.samples;
			transfers.push_back(job["handoff_ms"]);
		}
		// The empty handoff would bias the timed viewport. Drain in-flight probes first.
		if (waited == SETTLED / 2) {
			if (auto *rd = device()) rd->call("native_jobs_set_measured", false);
		}
	}
	if (waited <= SETTLED) {
		return true;
	}
	const double elapsed = drawing->viewport_get_measured_render_time_gpu(to->get_viewport_rid());
	times.push_back(std::isfinite(elapsed) && elapsed > 0 ? elapsed : -1);
	if (int(times.size()) < adaptive::Graph::Trial::frames) {
		return true;
	}
	costs.push_back(adaptive::Graph::Trial::viewport_p95(times));
	if (native_trial) {
		const Dictionary job = receipt();
		const auto now = counters(job);
		end_native();
		std::sort(transfers.begin(), transfers.end());
		const double cost = transfers.size() < 3 ? -1 : transfers[transfers.size() / 2];
		if (!now.completed(before, settled_taken, cost, costs.back())) {
			if (now.refused > before.refused) {
				say("fail upscale metalfx_temporal why=\"driver refused the task\"");
				note = "MetalFX refused, used FSR 2. " + String(job.get("why_not", ""));
			} else {
				note = "MetalFX has insufficient GPU timestamps";
			}
			costs.back() = -1;
		} else {
			handoff_ms = cost;
			note = vformat("MetalFX handoff %.4f ms", cost);
		}
	}
	times.clear();
	waited = 0;
	// (one that does not work here is not timed)
	do {
		way++;
	} while (way < MANY && (WAYS[way].scale < world_resolution::floor_scale(output.x, output.y, world_resolution::active_floor()) ||
			say(String("works upscale ") + WAYS[way].name).begins_with("no")) && (costs.push_back(-1), true));
	if (way < MANY) {
		if (WAYS[way].mode == Viewport::SCALING_3D_MODE_METALFX_TEMPORAL) {
			auto *rd = device();
			if (!rd || !offered(device_graph()) || bool(rd->call("native_jobs_measured"))) {
				finish(false);
				return false;
			}
			measuring_target = target_of(to);
			if (!temporal(measuring_target, output, true)) {
				finish(false);
				return false;
			}
			before = counters(receipt());
			last_sample = before.samples;
			native_trial = true;
			say("start upscale metalfx_temporal");
			save(); // A crash while testing a provider disqualifies it next time.
			rd->call("native_jobs_set_measured", true);
		}
		if (!put(to, way)) {
			finish(false);
			return false;
		}
		return true;
	}
	// Keep the inclusive viewport p95 for reporting. The dispatcher adds
	// the measured transfer separately, once per accepted native job.
	auto native = [](int i) { return WAYS[i].mode == Viewport::SCALING_3D_MODE_METALFX_TEMPORAL; };
	auto compute = [&](int i) { return costs[i] - (native(i) ? handoff_ms : 0); };
	double least = costs[0];
	for (int i = 1; i < MANY; i++) {
		if (costs[i] > 0) least = std::min(least, compute(i));
	}
	for (int i = 0; i < MANY && costs[0] > 0; i++) {
		if (costs[i] > 0) {
			const String result = say(vformat("sample upscale %s gpu=%.4f", WAYS[i].name, compute(i) - least));
			if (result.begins_with("error:")) {
				note += result.contains("no score") ? String("\n  Selection awaits a scored moving picture") : "\n  " + result.strip_edges();
			} else if (native(i)) {
				say(vformat("handoff metalfx %.6f", handoff_ms));
			}
		}
	}
	save();
	finish(true);
	return false;
}

String CommandDrawing::report() {
	if (measurement_status) {
		return measurement_status;
	}
	say("decide");
	String out = say("report").strip_edges();
	if (!note.is_empty()) out += "\n  " + note;
	for (int i = 0; i < int(costs.size()); i++) {
		out += costs[i] < 0 ? String() : vformat("\n  %s p95 %.2f ms", WAYS[i].name, costs[i]);
	}
	return out;
}

void CommandDrawing::_bind_methods() {
	ClassDB::bind_static_method("CommandDrawing", D_METHOD("graph"), &CommandDrawing::graph);
	ClassDB::bind_static_method("CommandDrawing", D_METHOD("capabilities", "size"), &CommandDrawing::capabilities);
	ClassDB::bind_static_method("CommandDrawing", D_METHOD("match_frame", "owner", "target_ms", "revision"), &CommandDrawing::match_frame);
	ClassDB::bind_static_method("CommandDrawing", D_METHOD("match_tasks", "owner", "target_ms", "revision", "allowed"), &CommandDrawing::match_tasks);
	ClassDB::bind_method(D_METHOD("say", "lines"), &CommandDrawing::say);
	ClassDB::bind_method(D_METHOD("settle", "viewport"), &CommandDrawing::settle);
	ClassDB::bind_method(D_METHOD("measure", "viewport"), &CommandDrawing::measure);
	ClassDB::bind_method(D_METHOD("report"), &CommandDrawing::report);
}
