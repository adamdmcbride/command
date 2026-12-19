// Private replacement for command_steady.o. Replay the same frozen island
// separately on portable, alternate and forced-decline paths. Compare saved
// frames across runs so history has the same length and temporal jitter.
#define command_frame original_frame
#include "../binding/command_steady.cpp"
#undef command_frame
#include <godot_cpp/classes/box_mesh.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>

void command_frame() {
	using E = Graph::Effects;
	static int frame = 0;
	static bool good = true;
	static const String mode = OS::get_singleton()->get_environment("COMMAND_EFFECT_TEST");
	static const bool cluster = mode == "cluster";
	static const bool screen = mode == "screen_zero" || mode == "screen_mixed";
	static const bool gather = cluster || screen || mode == "gather_shadow" || mode == "sky" || mode == "gather" || mode == "gather_base" || mode == "gather_ao" || mode == "gather_il";
	static const bool reject = OS::get_singleton()->get_environment("COMMAND_TEST_DECLINE_EFFECTS") == "1";
	if (frame < 0) return;
	if (!frame) {
		keeper.goal = Graph::Goal::Throughput;
		original_frame();
	}
	auto *of = tree();
	if (!of || !of->get_current_scene() || !of->get_root()->get_camera_3d()) return;
	auto *root = of->get_root();
	auto *camera = root->get_camera_3d();
	if (!effect_jobs || !geometry_device) {
		UtilityFunctions::print("EFFECT_FAIL missing interface");
		frame = -1;
		of->quit(1);
		return;
	}
	const RID view = root->get_viewport_rid();
	if (frame == 0) {
		Engine::get_singleton()->set_time_scale(0);
		of->get_current_scene()->set_process_mode(Node::PROCESS_MODE_DISABLED);
		// Island grass and water use TIME from before the first draw. Keep
		// the camera on a dedicated layer with deterministic casters.
		constexpr uint32_t layer = 1u << 19;
		camera->set_cull_mask(layer);
		camera->set_global_transform(Transform3D());
		camera->set_perspective(62, 0.1, 60);
		auto *sun = memnew(DirectionalLight3D);
		camera->add_child(sun);
		sun->set_layer_mask(layer);
		sun->set_cull_mask(layer);
		sun->set_shadow_caster_mask(layer);
		sun->set_shadow(true);
		sun->set_rotation(Vector3(-0.8, 0.4, 0));
		for (int i = 0; i < 10; ++i) {
			Ref<BoxMesh> box;
			box.instantiate();
			box->set_size(i ? Vector3(0.7, 2, 0.8) : Vector3(16, 0.3, 15));
			Ref<StandardMaterial3D> material;
			material.instantiate();
			material->set_roughness(i ? 0.4 : 0.1);
			material->set_albedo(i % 2 ? Color(0.95, 0.3, 0.2) : Color(0.3, 0.6, 0.9));
			box->set_material(material);
			auto *mesh = memnew(MeshInstance3D);
			camera->add_child(mesh);
			mesh->set_mesh(box);
			mesh->set_layer_mask(layer);
			mesh->set_position(i ? Vector3((i % 3 - 1) * 1.8, -0.5, -4.0 - i * 0.65) : Vector3(0, -1.6, -7));
		}
		// Two readers in one view. A single explicit fetch of level two
		// must retain the pyramid even with a nearest (non-mip) sampler.
		if (screen) {
			for (int i = 0; i < 2; ++i) {
				Ref<Shader> shader;
				shader.instantiate();
				const String read = i && mode == "screen_mixed" ?
						"texelFetch(back, ivec2(SCREEN_UV * vec2(textureSize(back, 2))), 2)" :
						"textureLod(back, SCREEN_UV, 0.0)";
				shader->set_code(String("shader_type spatial; render_mode unshaded; "
						"uniform sampler2D back : hint_screen_texture, filter_nearest, repeat_disable; "
						"void fragment() { ALBEDO = vec3(0.02, 0.1, 0.0) + 0.7 * ") + read + ".rgb; }");
				Ref<ShaderMaterial> material;
				material.instantiate();
				material->set_shader(shader);
				Ref<QuadMesh> quad;
				quad.instantiate();
				quad->set_material(material);
				auto *mesh = memnew(MeshInstance3D);
				mesh->set_layer_mask(layer);
				mesh->set_mesh(quad);
				mesh->set_position(Vector3(i ? 0.55 : -0.55, 0, -2));
				camera->add_child(mesh);
			}
		}
		Ref<Environment> air;
		air.instantiate();
		air->set_ssr_enabled(true);
		air->set_ssil_enabled(true);
		if (gather) air->set_ssao_enabled(true);
		air->set_volumetric_fog_enabled(true);
		air->set_volumetric_fog_temporal_reprojection_enabled(true);
		camera->set_environment(air);
		publish_passes(root);
	}
	// Straddle tag word boundaries, shrink the used prefix and grow it
	// again. Compare frames 510, 540 and 580 with the full-stride kit.
	if (cluster && (frame == 0 || frame == 516 || frame == 548)) {
		static OmniLight3D *lights[65] = {};
		const int count = frame == 0 ? 33 : frame == 516 ? 1 : 65;
		for (int i = 0; i < 65; ++i) {
			if (!frame) {
				auto *light = memnew(OmniLight3D);
				lights[i] = light;
				light->set_layer_mask(camera->get_cull_mask());
				light->set_cull_mask(camera->get_cull_mask());
				light->set_param(Light3D::PARAM_RANGE, 3.0);
				light->set_param(Light3D::PARAM_ENERGY, 0.35);
				light->set_position(Vector3((i % 13 - 6) * 0.5, 0.8, -4.0 - (i / 13) * 1.25));
				camera->add_child(light);
			}
			lights[i]->set_visible(i < count);
		}
		UtilityFunctions::print("CLUSTER_LIGHTS ", count);
	}
	const uint32_t apple = E::HISTORY | E::VOLUME_METAL | E::TRACE | E::INTEGRATE;
	uint32_t expected = E::ORDER | E::VOLUME_COPY | E::ATLAS;
#ifdef MACOS_ENABLED
	expected |= apple;
#endif
	const bool has_shadow = pass_device->has_method("studio_shadow_state");
	if (has_shadow && (mode == "native_shadow" || mode == "native_atlas" || mode == "gather_shadow")) expected |= E::NATIVE_SHADOW;
	if (gather) expected |= E::SSIL_GATHER | E::SSAO_GATHER;
#ifdef MACOS_ENABLED
	if (gather) expected |= E::SKY;
#endif
	uint32_t request = 0;
	if (mode == "metal") request = E::ORDER | E::ATLAS | apple;
	else if (mode == "transfer") request = E::ORDER | E::VOLUME_COPY | E::ATLAS;
	else if (mode == "trace") request = E::TRACE;
	else if (mode == "integrate") request = E::INTEGRATE;
	else if (mode == "atlas") request = E::ATLAS;
	else if (mode == "native_shadow") request = E::NATIVE_SHADOW;
	else if (mode == "native_atlas") request = E::ATLAS | E::NATIVE_SHADOW;
	else if (mode == "sky") request = E::SKY;
	else if (mode == "gather_shadow") request = E::NATIVE_SHADOW | E::SSIL_GATHER | E::SSAO_GATHER | (expected & E::SKY);
	else if (mode == "gather") request = expected & (E::SSIL_GATHER | E::SSAO_GATHER | E::SKY);
	else if (mode == "gather_il") request = E::SSIL_GATHER;
	else if (mode == "gather_ao") request = E::SSAO_GATHER;
	else if (!cluster && !screen && mode != "baseline" && mode != "gather_base") good = false;
	if (request & ~expected) good = false;
	if (frame == 480 || frame == 550) {
		const RID target = RenderingServer::get_singleton()->call("viewport_get_render_target", view);
		for (int i = 0; i < (gather ? int(PassChoice::Task::Count) - int(PassChoice::Task::ShadowOrder) : has_shadow ? 8 : 7); ++i) {
			const bool alternate = frame == 480 && (request & (1u << (i < 8 ? i : i + 16)));
			geometry_device->call("studio_geometry", view, target, 1000 + frame, alternate, false,
					int(PassChoice::Task::ShadowOrder) + i);
		}
	}
	if (frame == 510 || frame == 540 || frame == 580) {
		const uint64_t state = pass_device->call("studio_effects_state");
		const uint32_t mask = gather ? E::MASK : 255u;
		const uint32_t used = frame < 550 ? request : 0;
		const uint32_t declined = reject ? used & (apple | E::NATIVE_SHADOW) : 0;
		const uint64_t counts = has_shadow ? uint64_t(pass_device->call("studio_shadow_state")) : 0;
		const uint32_t direct = uint32_t(counts), fallback = uint32_t(counts >> 32);
		if (used & E::NATIVE_SHADOW) good &= reject ? !direct && fallback > 0 : direct > 0;
		else good &= counts == 0;
		const auto pixels = root->get_texture()->get_image()->get_data();
		bool varied = false;
		for (int64_t i = 4; i < pixels.size(); ++i) varied |= pixels[i] != pixels[i % 4];
		good &= varied && pixels.size() > 0 && (state & mask) == (expected | (has_shadow ? state & E::NATIVE_SHADOW : 0u)) &&
				((state >> 8) & E::MASK) == (used & ~declined) && ((state >> 16) & E::MASK) == declined;
		const String path = OS::get_singleton()->get_environment("COMMAND_EFFECT_OUT") + String::num_int64(frame);
		auto file = FileAccess::open(path, FileAccess::WRITE);
		if (file.is_valid()) file->store_buffer(pixels);
		else good = false;
		UtilityFunctions::print("EFFECT_IMAGE frame=", frame, " bytes=", pixels.size(), " state=", state, " active=",
				Passes{ uint64_t(pass_device->call("studio_passes_state")) }.active(),
				" direct=", direct, " fallback=", fallback, " expected=", expected, " used=", (state >> 8) & E::MASK, " declined=", declined, " varied=", varied);
	}
	if (++frame == 581) {
		UtilityFunctions::print(good ? "EFFECT_PASS" : "EFFECT_FAIL");
		frame = -1;
		of->quit(good ? 0 : 1);
	}
}
