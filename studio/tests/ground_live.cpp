// Private replacement for command_steady.o. Isolate the GPU cost of
// different meshes and compare the same frame before and after handback.
#define command_frame ordinary_frame
#include "../binding/command_steady.cpp"
#undef command_frame
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>

void command_frame() {
	static int count = 0;
	static int starting = 0;
	static int64_t medium = 0;
	static bool good = true;
	static PackedByteArray original;
	static std::vector<double> samples;
	static GroundWork baseline;
	constexpr GroundDetail sequence[] = { {}, { 1, false }, { 2, false }, { 2, true }, { 1, true }, { 0, true }, {} };
	if (count < 0) return;
	if (count < 90) ordinary_frame();
	auto *of = tree();
	if (!of || !of->get_current_scene() || !of->get_root()->get_camera_3d() || !pass_device) {
		if (++starting == 300 && of) {
			UtilityFunctions::print("GROUND_FAIL startup");
			of->quit(1);
			count = -1;
		}
		return;
	}
	auto *scene = of->get_current_scene();
	auto *root = of->get_root();
	if (++count < 90) return;
	if (count == 90) {
		scene->set_process_mode(Node::PROCESS_MODE_DISABLED);
		Engine::get_singleton()->set_time_scale(0);
		keeper.reset_layouts(0);
		publish_geometry(root);
	}
	const int phase = (count - 90) / 90;
	const int frame = (count - 90) % 90;
	const auto requested = sequence[phase];
	if (frame == 0) {
		command::CommandGround::set_graph_detail(root->get_instance_id(), requested);
		samples.clear();
	}
	if (frame >= 30) {
		samples.push_back(RenderingServer::get_singleton()->viewport_get_measured_render_time_gpu(root->get_viewport_rid()));
	}
	if (frame != 89) return;
	const auto work = command::CommandGround::work(root);
	const Ref<Image> image = root->get_texture()->get_image();
	const PackedByteArray pixels = image->get_data();
	if (phase == 0) {
		baseline = work;
		original = pixels;
	}
	good &= work.matches(requested) && work.grass_vertices > 0 && work.wave_vertices > 0;
	if (phase == 1) medium = work.grass_vertices;
	if (requested.grass == 2) good &= work.grass_vertices < medium;
	good &= (work.grass_vertices < baseline.grass_vertices) == (requested.grass > 0);
	good &= (work.wave_vertices < baseline.wave_vertices) == requested.coarse_water;
	good &= pixels.size() == original.size() && pixels.size() > 0;
	int64_t error = 0;
	bool varied = false;
	for (int i = 0; i < std::min(original.size(), pixels.size()); ++i) {
		error += std::abs(int(pixels[i]) - original[i]);
		if (i >= 12) varied |= pixels[i] != pixels[i - 12];
	}
	good &= varied;
	if (requested == GroundDetail{}) good &= error == 0;
	std::sort(samples.begin(), samples.end());
	good &= samples[30] > 0;
	UtilityFunctions::print("GROUND_COST ", phase, " grass=", work.grass_vertices, " waves=", work.wave_vertices,
			" gpu_ms=", samples[30], " p95_ms=", samples[57], " mean_byte_delta=", double(error) / std::max<int64_t>(1, pixels.size()));
	if (OS::get_singleton()->has_environment("COMMAND_GROUND_CAPTURES")) {
		good &= image->save_png(OS::get_singleton()->get_environment("COMMAND_GROUND_CAPTURES").path_join(String::num_int64(phase) + ".png")) == OK;
	}
	if (phase + 1 == int(std::size(sequence))) {
		// Miss the handback while detached and paused. The ordinary frame
		// callback must reconcile an unchanged request after re-entry.
		auto *land = Object::cast_to<command::CommandGround>(scene->get_node_or_null("Land"));
		if (land) {
			command::CommandGround::set_graph_detail(root->get_instance_id(), { 2, true });
			scene->remove_child(land);
			command::CommandGround::set_graph_detail(root->get_instance_id(), {});
			scene->add_child(land);
			good &= !command::CommandGround::work(root).matches({});
			ordinary_frame();
			good &= command::CommandGround::work(root).matches({});
		} else {
			good = false;
		}
		original.clear();
		UtilityFunctions::print(good ? "GROUND_PASS" : "GROUND_FAIL");
		count = -1;
		of->quit(good ? 0 : 1);
	}
}
