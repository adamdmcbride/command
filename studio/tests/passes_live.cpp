// Private replacement for command_steady.o. A Studio 3D starter, two
// local lights, then a third light and a full-size effects environment.
#define command_frame ordinary_frame
#include "../binding/command_steady.cpp"
#undef command_frame
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/omni_light3d.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>

namespace {
using P = adaptive::Passes;
constexpr uint32_t effects = P::SHADOW_LOD | P::SSR | P::SSIL | P::SSAO | P::FOG;
bool good = true;
void require_pass(bool value, const char *name) {
	if (!value) {
		good = false;
		UtilityFunctions::print("PASSES_BAD ", name);
	}
}
void lamp(Node *parent, float x) {
	auto *light = memnew(OmniLight3D);
	parent->add_child(light);
	light->set_position(Vector3(x, 3, 8));
	light->set_param(Light3D::PARAM_RANGE, 18);
}
}

void command_frame() {
	static int count = 0;
	static uint64_t started = 0;
	static PackedByteArray reference;
	static double now = 100;
	if (count < 0) return;
	if (count < 2) ordinary_frame();
	auto *of = tree();
	if (!of || !of->get_current_scene() || !of->get_root()->get_camera_3d()) return;
	auto *root = of->get_root();
	auto *scene = of->get_current_scene();
	auto *camera = root->get_camera_3d();
	if (!count) {
		started = ticks();
		lamp(scene, -3);
		lamp(scene, 3);
		++count;
		return;
	}
	if (count == 1) {
		if (!keeper.lighting.comparisons && ticks() - started < 19000000) return;
		UtilityFunctions::print("PASSES_NORMAL ", JSON::stringify(CommandDrawing::graph()));
		require_pass(keeper.automatic_60 && rate_set == 60 && pass_device && geometry_device, "Studio 60 FPS");
		if (!pass_device || !geometry_device) {
			count = -1;
			of->quit(1);
			return;
		}
		require_pass((keeper.passes.available() & P::LISTS) && keeper.passes.layout() == 2, "two lights eligible");
		require_pass(keeper.lighting.comparisons > 0 && keeper.lighting.baseline_ms > 0 &&
				keeper.lighting.alternate_ms > 0, "automatic light timings");
		scene->set_process_mode(Node::PROCESS_MODE_DISABLED);
		Engine::get_singleton()->set_time_scale(0);
		keeper.reset_layouts(now);
		publish_geometry(root);
	}
	const RID view = root->get_viewport_rid();
	auto actual = []() { return P{ uint64_t(pass_device->call("studio_passes_state")) }; };
	if (count == 22 || count == 42) {
		const auto pixels = root->get_texture()->get_image()->get_data();
		if (count == 22) {
			require_pass(!(actual().used() & P::LISTS), "cluster baseline");
			reference = pixels;
			const RID target = RenderingServer::get_singleton()->call("viewport_get_render_target", view);
			pass_device->call("studio_geometry", view, target, 9000, true, false, 1);
		} else {
			const P p = actual();
			int differences = 0;
			bool varied = false;
			for (int64_t i = 0; i < std::min(reference.size(), pixels.size()); ++i) {
				differences += reference[i] != pixels[i];
				varied |= pixels[i] != pixels[i % 4];
			}
			UtilityFunctions::print("PASSES_PIXELS bytes=", pixels.size(), " different=", differences, " used=", p.used());
			require_pass((p.used() & P::LISTS) && p.layout() == 2, "object lists");
			require_pass(varied && pixels.size() == reference.size() && !differences, "same light image");
			reference.clear();
			lamp(scene, 0);
		}
	}
	if (count == 52) {
		const P p = actual();
		require_pass(!(p.used() & P::LISTS) && !(p.available() & P::LISTS) &&
				double(pass_device->call("studio_geometry_time", 1)) < 0, "third light forces clusters");
		auto *sun = memnew(DirectionalLight3D);
		sun->set_shadow(true);
		scene->add_child(sun);
		Ref<Environment> air;
		air.instantiate();
		air->set_ssr_enabled(true);
		air->set_ssil_enabled(true);
		air->set_ssao_enabled(true);
		air->set_volumetric_fog_enabled(true);
		camera->set_environment(air);
	}
	// A second run starts at the kit's normal half resolution. Give
	// Studio spare time to promote each effect, then return the view.
	const uint32_t half = P::SSR | P::SSIL | P::SSAO;
	if (count >= 70 && OS::get_singleton()->has_environment("COMMAND_TEST_HALF")) {
		const P p = actual();
		if (count == 70) {
			require_pass(p.authored_half() == half && (p.used() & half) == half, "authored sampling");
			submit_frame(of, { now, 16, 2, 4 }, true);
			for (int i = 0; i < 1100; ++i) {
				now += 1.0 / 60;
				submit_frame(of, { now, 1000.0 / 60, 2, 4 });
			}
		} else if (count == 85) {
			UtilityFunctions::print("PASSES_PROMOTED used=", p.used(), " requested=", sent_tasks, " active=", p.active());
			require_pass((p.active() & half) == half && !(p.used() & half) && sent_tasks == (half << 16), "three full-size passes");
			scene->add_to_group(world_resolution::APPLIED);
			submit_frame(of, { now + 1, 16, 2, 4 });
		} else if (count == 100) {
			require_pass((p.used() & half) == half && !sent_tasks, "match gets its own sampling");
			UtilityFunctions::print(good ? "PASSES_HALF_PASS" : "PASSES_HALF_FAIL");
			count = -1;
			of->quit(good ? 0 : 1);
			return;
		}
		++count;
		return;
	}
	const bool match = OS::get_singleton()->has_environment("COMMAND_TEST_MATCH");
	if (match && count >= 70 && count <= 120) {
		if (count == 70) {
			share_layouts = true;
			scene->add_to_group(world_resolution::APPLIED);
		}
		Dictionary allowed;
		for (const auto &job : sampling_jobs) allowed[job.name] = true;
		CommandDrawing::match_tasks(scene, 1000.0 / 60, 1, allowed);
		require_pass(pending_match.sampling == effects, "root match lent all five tasks");
	}
	if (count >= 70 && count <= 130 && count % 10 == 0) {
		// Real renderer, synthetic timing. Inputs make each change save
		// 2 ms so the graph can exercise each independent trial.
		const int step = (count - 70) / 10;
		const P p = actual();
		UtilityFunctions::print("PASSES_STEP ", step, " available=", p.available(), " applied=", p.used(),
				" active=", p.active(), " requested=", sent_tasks);
		require_pass((p.available() & effects) == effects, "all pass alternatives available");
		require_pass((p.used() & effects) == sent_tasks, "requested pass actually drawn");
		if (step == 0) submit_frame(of, { now, 16, 2, 8 }, true);
		if (step < 5) {
			const double ms = 28 - step * 2;
			for (int i = 0; i < 230 && keeper.requests() == (p.used() & effects); ++i) {
				now += ms / 1000;
				submit_frame(of, { now, ms, 2, ms });
			}
			require_pass(keeper.requests() == uint32_t((4 << step) - 2), "one new pass under pressure");
		} else if (step == 5) {
			require_pass((p.used() & effects) == effects, "all five paths active");
			UtilityFunctions::print("PASSES_LOWERED ", JSON::stringify(CommandDrawing::graph()));
			if (match) {
				require_pass(keeper.match.owner == scene->get_instance_id() && keeper.claimed.owns(SIZE) &&
						keeper.claimed.owns(SHADOWS), "the client kept resolution and shadow atlas");
				// Simulate no renewal before the next real draw. Do not
				// submit another sample to clear the request for us.
				pending_match = {};
				++count;
				return;
			}
			for (int i = 0; i < 1250; ++i) {
				now += 1.0 / 60;
				submit_frame(of, { now, 1000.0 / 60, 2, 4 });
			}
		} else {
			require_pass(!(p.used() & effects) && !sent_tasks, match ? "stale grant revoked" : "headroom restores quality");
			const Ref<Environment> air = camera->get_environment();
			require_pass(air->is_ssr_enabled() && air->is_ssil_enabled() && air->is_ssao_enabled() &&
					air->is_volumetric_fog_enabled() && root->get_scaling_3d_scale() == 1, "effects and world preserved");
			UtilityFunctions::print(good ? "PASSES_LIVE_PASS" : "PASSES_LIVE_FAIL");
			count = -1;
			of->quit(good ? 0 : 1);
			return;
		}
	}
	++count;
}
