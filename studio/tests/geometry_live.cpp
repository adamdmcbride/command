// Replace command_steady.o in a private player. Run Studio's 3D starter
// through the ordinary graph, then freeze it for untimed pixel readbacks.
#define command_frame ordinary_frame
#include "../binding/command_steady.cpp"
#undef command_frame
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>

void command_frame() {
	static uint64_t started = 0;
	static int check = 0;
	static bool ok = true;
	static int64_t before = 0;
	static int64_t pipelines = 0;
	static PackedByteArray reference;
	if (!check) {
		const bool was_split = keeper.geometry.alternate();
		ordinary_frame();
		if (keeper.geometry.alternate() && !was_split) pipelines = command_draw_pipelines();
		if (was_split && !keeper.geometry.alternate()) {
			UtilityFunctions::print("GEOMETRY_SWITCH draw_compilations=", command_draw_pipelines() - pipelines);
		}
	}
	auto *of = tree();
	if (!of || !of->get_current_scene() || !of->get_root()->get_camera_3d()) return;
	auto *root = of->get_root();
	if (!check) {
		if (!started) started = ticks();
		// The first switch may incur a cold pipeline. Give the normal
		// controller time for its ten-second retry at either cap.
		if (ticks() - started < 20000000 && !keeper.geometry.comparisons) return;
		const Dictionary jobs = CommandDrawing::device_graph();
		UtilityFunctions::print("GEOMETRY_LIVE ", JSON::stringify(CommandDrawing::graph()));
		ok = geometry_device && keeper.geometry.comparisons == 1 && !keeper.adjustments &&
				keeper.geometry.baseline_ms > 0 && keeper.geometry.alternate_ms > 0 &&
				int64_t(jobs.get("clustered_tile", 0)) > 10 && int64_t(jobs.get("clustered_split", 0)) > 10;
		if (!ok) {
			UtilityFunctions::print("GEOMETRY_LIVE_FAIL");
			check = -1;
			of->quit(1);
			return;
		}
		of->get_current_scene()->set_process_mode(Node::PROCESS_MODE_DISABLED);
		Engine::get_singleton()->set_time_scale(0); // shader TIME drives grass and water
	}
	if (check < 0) return;
	if (check % 20 == 0) {
		const auto jobs = CommandDrawing::device_graph();
		if (check == 80) {
			// A scale mismatch must revoke the split and report the
			// refusal once, even if no more samples were requested.
			const double refusal = geometry_device->call("studio_geometry_time");
			const double after = geometry_device->call("studio_geometry_time");
			ok &= refusal < 0 && after == 0;
			UtilityFunctions::print("GEOMETRY_REFUSAL result=", refusal, " after=", after);
			UtilityFunctions::print(ok ? "GEOMETRY_LIVE_PASS" : "GEOMETRY_LIVE_FAIL");
			reference.clear();
			check = -1;
			of->quit(ok ? 0 : 1);
			return;
		}
		const bool split_default = keeper.passes.offers_tile();
		if (check) {
			const bool split = split_default != (check == 40);
			const int64_t count = jobs.get(split ? "clustered_split" : "clustered_tile", 0);
			auto image = root->get_texture()->get_image();
			PackedByteArray pixels = image.is_valid() ? image->get_data() : PackedByteArray();
			if (check == 20) reference = pixels;
			int64_t differences = 0;
			bool varied = false;
			for (int64_t i = 4; i < pixels.size(); ++i) varied |= pixels[i] != pixels[i % 4];
			for (int64_t i = 0; i < std::min(reference.size(), pixels.size()); ++i) differences += reference[i] != pixels[i];
			UtilityFunctions::print("GEOMETRY_PIXELS split=", split, " draws=", count - before,
					" bytes=", pixels.size(), " differences=", differences, " varied=", varied);
			ok &= varied && count - before >= 18 && pixels.size() == reference.size() && differences == 0;
		}
		const RID view = root->get_viewport_rid();
		const RID target = RenderingServer::get_singleton()->call("viewport_get_render_target", view);
		before = jobs.get(split_default != (check == 20) ? "clustered_split" : "clustered_tile", 0);
		geometry_device->call("studio_geometry", view, target, 10000 + check, check == 20 || check == 60, false);
		if (check == 60) root->set_scaling_3d_scale(0.8f);
	}
	++check;
}
