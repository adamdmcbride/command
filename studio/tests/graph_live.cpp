// Private windowed player test. Replace command_steady.o, as in steady_view.cpp.
// Use a clean 1920x1080 3D fixture. No synthetic approvals or scores.
#define command_frame ordinary_frame
#include "../binding/command_steady.cpp"
#undef command_frame

void command_frame() {
	static int frames = 0;
	static Ref<CommandDrawing> calibration;
	static RID waiting;
	static bool testing_grant = false;
	static bool isolated = false;
	static bool finished = false;
	if (finished) return;
	if (!testing_grant) ordinary_frame();
	auto *scene = tree();
	if (!scene || !scene->get_current_scene() || !scene->get_root()->get_camera_3d() || ++frames < 20) return;
	auto *view = scene->get_root();
	auto *device = RenderingServer::get_singleton()->get_rendering_device();
	const auto target = [](Viewport *v) -> RID {
		return RenderingServer::get_singleton()->call("viewport_get_render_target", v->get_viewport_rid());
	};
	if (!testing_grant && frames == 20) {
		// A calibration in one view must never count as the grant of a second.
		auto *other = memnew(SubViewport);
		view->add_child(other);
		other->set_size(view->get_size());
		waiting = target(other);
		if (!device || !bool(device->call("studio_route_temporal", waiting, view->get_size(), false))) {
			scene->quit(1);
			return;
		}
		calibration.instantiate();
	}
	if (!testing_grant) {
		if (calibration.is_null() || calibration->measure(view)) return;
		isolated = int(device->call("studio_temporal_state", waiting)) == 0;
		device->call("studio_route_temporal", waiting, Vector2i(), false);
		// Force a grant in this private test only. Never save the result as
		// an approved technique or modify the dispatcher's picture scores.
		if (!bool(device->call("studio_route_temporal", target(view), view->get_size(), false))) {
			scene->quit(1);
			return;
		}
		view->set_scaling_3d_mode(Viewport::SCALING_3D_MODE_METALFX_TEMPORAL);
		view->set_scaling_3d_scale(0.67f);
		testing_grant = true;
		frames = 0;
		return;
	}
	const Dictionary jobs = CommandDrawing::device_graph();
	const Dictionary task = jobs.get("metalfx_temporal", Dictionary());
	const Dictionary commands = jobs.get("commands", Dictionary());
	const bool refuse = OS::get_singleton()->get_environment("COMMAND_MFX_REFUSE") == "1";
	const int64_t taken = task.get("taken_frames", 0);
	const int64_t refused = task.get("refused_frames", 0);
	const bool routed = refuse ? (refused > 0 && taken == 0 && int64_t(jobs.get("fsr2", 0)) >= 2 * refused) :
			(taken > 0 && refused == 0 && int64_t(commands.get("callbacks", 0)) >= taken);
	const int result = device->call("studio_temporal_state", target(view));
	UtilityFunctions::print("GRANT isolated=", isolated, " result=", result);
	const bool ok = isolated && result == (refuse ? -1 : 1) && bool(jobs.get("mesa_vulkan", false)) && int64_t(commands.get("draw", 0)) > 0 &&
			bool(task.get("handoff", false)) && routed && !world_resolution::measuring(view);
	UtilityFunctions::print("GRAPH_LIVE ", JSON::stringify(jobs));
	UtilityFunctions::print(calibration->report());
	UtilityFunctions::print(ok ? "GRAPH_LIVE_PASS" : "GRAPH_LIVE_FAIL");
	finished = true;
	calibration.unref();
	scene->quit(ok ? 0 : 1);
}
