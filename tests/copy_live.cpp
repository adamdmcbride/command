// Private replacement for command_steady.o. Run against the 3D starter
// with and without COMMAND_TEST_DECLINE_SCREEN_COPY=1.
#define command_frame ordinary_frame
#include "../binding/command_steady.cpp"
#undef command_frame
#include <godot_cpp/classes/box_mesh.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>

void command_frame() {
	using P = adaptive::Passes;
	static int step = 0;
	static uint64_t start = 0;
	static bool ok = true;
	static PackedByteArray reference;
	static MeshInstance3D *solid = nullptr;
	if (step < 0) return;
	if (!step) ordinary_frame();
	auto *of = tree();
	if (!of || !of->get_current_scene() || !of->get_root()->get_camera_3d()) return;
	auto *root = of->get_root();
	auto *camera = root->get_camera_3d();
	const bool refuse = OS::get_singleton()->get_environment("COMMAND_TEST_DECLINE_SCREEN_COPY") == "1";
	if (!start) {
		start = ticks();
		constexpr uint32_t layer = 1u << 19;
		camera->set_cull_mask(layer);
		Ref<Environment> env;
		env.instantiate();
		camera->set_environment(env);
		root->set_screen_space_aa(Viewport::SCREEN_SPACE_AA_DISABLED);
		Ref<BoxMesh> box;
		box.instantiate();
		Ref<StandardMaterial3D> color;
		color.instantiate();
		color->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
		color->set_albedo(Color(0.8, 0.4, 0.1));
		box->set_material(color);
		solid = memnew(MeshInstance3D);
		solid->set_mesh(box);
		solid->set_layer_mask(layer);
		camera->add_child(solid);
		solid->set_position(Vector3(-0.7, 0, -3));
		Ref<Shader> shader;
		shader.instantiate();
		shader->set_code(R"(
shader_type spatial;
render_mode unshaded, cull_disabled, depth_test_disabled;
uniform sampler2D screen : hint_screen_texture, filter_linear_mipmap;
void vertex() { POSITION = vec4(VERTEX.xy, 1.0, 1.0); }
void fragment() {
	ALBEDO = textureLod(screen, SCREEN_UV, SCREEN_UV.y < 0.5 ? 0.0 : 2.0).bgr;
})");
		Ref<ShaderMaterial> material;
		material.instantiate();
		material->set_shader(shader);
		Ref<QuadMesh> quad;
		quad.instantiate();
		quad->set_size(Vector2(2, 2));
		quad->set_material(material);
		auto *reader = memnew(MeshInstance3D);
		reader->set_mesh(quad);
		reader->set_layer_mask(layer);
		camera->add_child(reader);
		reader->set_position(Vector3(0, 0, -1));
		return;
	}
	if (!step) {
		const bool done = keeper.transfer.comparisons && (refuse ? keeper.metal_blocked : keeper.metal_copy.comparisons > 0);
		if (!done && ticks() - start < 24000000) return;
		UtilityFunctions::print("COPY_LIVE ", JSON::stringify(CommandDrawing::graph()));
		ok &= done && geometry_device && pass_device;
		if (!geometry_device || !pass_device) {
			step = -1;
			of->quit(1);
			return;
		}
		of->get_current_scene()->set_process_mode(Node::PROCESS_MODE_DISABLED);
		Engine::get_singleton()->set_time_scale(0);
		keeper.reset_layouts(0);
		publish_geometry(root);
	}
	if (++step < 20) return;
	const RID view = root->get_viewport_rid();
	const RID target = RenderingServer::get_singleton()->call("viewport_get_render_target", view);
	const P p{ uint64_t(pass_device->call("studio_passes_state")) };
	const auto pixels = root->get_texture()->get_image()->get_data();
	if (step == 20) reference = pixels;
	int64_t changed = 0;
	bool varied = false;
	for (int64_t i = 0; i < std::min(reference.size(), pixels.size()); ++i) {
		changed += pixels[i] != reference[i];
		varied |= pixels[i] != pixels[i % 4];
	}
	// Change the source between comparisons so a skipped copy cannot pass.
	const bool displaced = step % 2;
	const uint64_t want = step < 22 ? 0 : step < 24 ? P::TRANSFER : refuse ? P::TRANSFER | P::DECLINED : P::METAL;
	const uint64_t got = p.data & (P::TRANSFER | P::DECLINED | P::METAL);
	ok &= varied && pixels.size() == reference.size() && (displaced ? changed > 1000 : changed == 0) && got == want;
	UtilityFunctions::print("COPY_PIXELS ", step, " bytes=", pixels.size(), " changed=", changed,
			" layout=", p.data >> 48, " want=", want >> 48, " actual=", got >> 48);
	if (step == 24) {
		UtilityFunctions::print(ok ? "COPY_PASS" : "COPY_FAIL");
		step = -1;
		of->quit(ok ? 0 : 1);
		return;
	}
	solid->set_position(Vector3(displaced ? -0.7 : 0.7, 0, -3));
	geometry_device->call("studio_geometry", view, target, 8100 + step, step == 21 || step == 22, false, int(PassChoice::Task::Transfer));
	geometry_device->call("studio_geometry", view, target, 8200 + step, step == 23, false, int(PassChoice::Task::MetalCopy));
}
