// Private replacement for command_steady.o. Time the live 3D starter,
// then freeze it and compare the four combinations without timing readbacks.
#define command_frame ordinary_frame
#include "../binding/command_steady.cpp"
#undef command_frame
#include <godot_cpp/classes/box_mesh.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>

void command_frame() {
	using P = adaptive::Passes;
	static int stage = 0;
	static int setup = 0;
	static bool ok = true;
	static uint64_t start = 0;
	static PackedByteArray reference;
	if (stage < 0) return;
	if (!stage) ordinary_frame();
	auto *of = tree();
	if (!of || !of->get_current_scene() || !of->get_root()->get_camera_3d()) return;
	auto *root = of->get_root();
	auto *camera = root->get_camera_3d();
	if (!start) {
		start = ticks();
		Ref<Environment> simple;
		simple.instantiate();
		camera->set_environment(simple);
		root->set_screen_space_aa(Viewport::SCREEN_SPACE_AA_DISABLED);
		return;
	}
	// Keep the starter's original grass and water first. Their vertex
	// shaders need the material-specific pass even with effects disabled.
	if (++setup <= 60) {
		if (setup == 40 && geometry_device) {
			const RID view = root->get_viewport_rid();
			const RID target = RenderingServer::get_singleton()->call("viewport_get_render_target", view);
			geometry_device->call("studio_geometry", view, target, 7900, true, false, int(PassChoice::Task::Depth));
		}
		if (setup < 60) return;
		const bool guarded = geometry_device && !(keeper.passes.available() & P::DEPTH) &&
				(keeper.passes.active() & P::DEPTH) && !(keeper.passes.used() & P::DEPTH) &&
				double(geometry_device->call("studio_geometry_time", int(PassChoice::Task::Depth))) < 0;
		ok &= guarded;
		UtilityFunctions::print("LAYOUT_MATERIAL ", guarded);
		// Use overlapping solids with ordinary materials on an isolated layer.
		constexpr uint32_t layer = 1u << 19;
		camera->set_cull_mask(layer);
		for (int i = 0; i < 9; ++i) {
			Ref<StandardMaterial3D> material;
			material.instantiate();
			material->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
			material->set_albedo(Color(0.2 + 0.08 * i, 0.65, 0.9 - 0.08 * i));
			Ref<BoxMesh> box;
			box.instantiate();
			box->set_material(material);
			auto *piece = memnew(MeshInstance3D);
			piece->set_mesh(box);
			piece->set_layer_mask(layer);
			camera->add_child(piece);
			piece->set_position(Vector3((i - 4) * 0.58, (i % 3 - 1) * 0.23, -4.0 - 0.2 * i));
		}
		start = ticks();
		return;
	}
	if (!stage) {
		if ((!keeper.depth.comparisons || !keeper.post.comparisons) && ticks() - start < 25000000) return;
		UtilityFunctions::print("LAYOUT_LIVE ", JSON::stringify(CommandDrawing::graph()));
		if (!geometry_device || !pass_device) {
			stage = -1;
			of->quit(1);
			return;
		}
		ok &= keeper.automatic_60 && rate_set == 60 && keeper.depth.comparisons && keeper.post.comparisons &&
				keeper.depth.baseline_ms > 0 && keeper.depth.alternate_ms > 0 &&
				keeper.post.baseline_ms > 0 && keeper.post.alternate_ms > 0;
		of->get_current_scene()->set_process_mode(Node::PROCESS_MODE_DISABLED);
		Engine::get_singleton()->set_time_scale(0);
		keeper.reset_layouts(0);
		publish_geometry(root);
	}
	if (++stage % 20 != 0) return;
	const RID view = root->get_viewport_rid();
	const RID target = RenderingServer::get_singleton()->call("viewport_get_render_target", view);
	const P p{ uint64_t(pass_device->call("studio_passes_state")) };
	const int depth = int(PassChoice::Task::Depth), post = int(PassChoice::Task::Post);
	if (stage == 100) {
		const bool required = (p.active() & P::DEPTH) && !(p.available() & P::DEPTH) && !(p.used() & P::DEPTH) &&
				double(geometry_device->call("studio_geometry_time", depth)) < 0;
		UtilityFunctions::print("LAYOUT_REQUIRED ", required);
		ok &= required;
		UtilityFunctions::print(ok ? "LAYOUT_PASS" : "LAYOUT_FAIL");
		stage = -1;
		of->quit(ok ? 0 : 1);
		return;
	}
	const auto pixels = root->get_texture()->get_image()->get_data();
	if (stage == 20) reference = pixels;
	int64_t changed = 0;
	bool varied = false;
	for (int64_t i = 0; i < std::min(reference.size(), pixels.size()); ++i) {
		changed += pixels[i] != reference[i];
		varied |= pixels[i] != pixels[i % 4];
	}
	const uint32_t mask = P::SUBPASS | P::DEPTH;
	const uint32_t expected = (stage == 40 || stage == 80 ? P::DEPTH : 0) | (stage >= 60 ? P::SUBPASS : 0);
	ok &= (p.available() & mask) == mask && (p.used() & mask) == expected && (p.active() & mask) == (mask ^ expected);
	ok &= varied && reference.size() == pixels.size() && changed == 0;
	UtilityFunctions::print("LAYOUT_PIXELS ", stage, " bytes=", pixels.size(), " changed=", changed,
			" available=", p.available(), " used=", p.used(), " active=", p.active());
	if (stage == 80) {
		camera->get_environment()->set_ssao_enabled(true);
		return;
	}
	geometry_device->call("studio_geometry", view, target, 8000 + stage, stage != 40, false, depth);
	geometry_device->call("studio_geometry", view, target, 9000 + stage, stage >= 40, false, post);
}
