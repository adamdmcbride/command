// Headless integration test. Link in place of command_steady.o in a private
// test build. The game contains the unmodified foundation/upscaler_v1.gd.
#define command_frame ordinary_frame
#include "../binding/command_steady.cpp"
#undef command_frame
#include "../binding/command_drawing.h"
#include <godot_cpp/classes/resource_loader.hpp>

void command_frame() {
	static bool tested = false;
	auto *of = tree();
	if (tested || !of || !of->get_root() || !of->get_current_scene()) {
		return;
	}
	tested = true;
	int passed = 0, failed = 0;
	auto check = [&](bool ok, const char *label) {
		if (ok) {
			++passed;
		} else {
			++failed;
			UtilityFunctions::push_error("VIEW_FAIL ", label);
		}
	};
	auto *root = of->get_root();
	auto *sub = memnew(SubViewport);
	root->add_child(sub);
	auto *mini = memnew(Node);
	sub->add_child(mini);
	mini->add_to_group(world_resolution::APPLIED);
	check(claims(of).shadows && !claims(of).view && world_resolution::applied_view(sub), "separate viewport");

	auto *first = memnew(Node);
	auto *second = memnew(Node);
	root->add_child(first);
	root->add_child(second);
	first->add_to_group(world_resolution::APPLIED);
	second->add_to_group(world_resolution::APPLIED);
	Engine::get_singleton()->set_max_fps(0);
	state = 1;
	submit_frame(of, { 1 });
	check(keeper.claimed.view && keeper.rates.size() == 1, "root match holds its cap");
	first->remove_from_group(world_resolution::APPLIED);
	check(claims(of).view, "successor survives first exit");
	root->set_mesh_lod_threshold(1.25f);
	root->set_scaling_3d_scale(1);
	for (int i = 1; i <= 200; ++i) {
		submit_frame(of, { 1 + i * 0.04, 40, 2, 40 });
	}
	Dictionary report = CommandDrawing::graph();
	check(int64_t(report["calls"]) == 201 && bool(report["external_view"]) && bool(report["external_scale"]) &&
			bool(report["external_shadows"]) && int64_t(report["adjustments"]) == 2, "profile reports frame decisions");
	report["calls"] = -1;
	check(int64_t(CommandDrawing::graph()["calls"]) == 201, "inspection does not submit a frame or alter the graph");
	root->set_scaling_3d_scale(0.9f);
	check(float(CommandDrawing::graph()["scale"]) == 1, "a later write does not change the last decision");
	root->set_scaling_3d_scale(1);
	idle = "hidden";
	submit_frame(of, { 9.5, 40, 2, 40 });
	check(keeper.last == Graph::Decision::Reconcile, "resume reconciles before sampling");
	check(root->get_mesh_lod_threshold() == 1.25f && root->get_scaling_3d_scale() == 1 &&
			Engine::get_singleton()->get_max_fps() == 0, "match settings under sustained pressure");
	second->remove_from_group(world_resolution::APPLIED);
	submit_frame(of, { 10 });
	check(!keeper.claimed.view && keeper.claimed.shadows && keeper.rates.size() == 2, "root released, atlas still held");
	mini->remove_from_group(world_resolution::APPLIED);
	submit_frame(of, { 11 });
	check(!bool(CommandDrawing::graph()["external_shadows"]), "profile follows atlas handback");
	check(!keeper.claimed.shadows, "final atlas handback");

	const Ref<Resource> script = ResourceLoader::get_singleton()->load("res://upscaler_v1.gd");
	check(script.is_valid(), "load slot");
	if (script.is_valid()) {
		Dictionary facts;
		facts["method"] = "forward_plus";
		Variant owner = script->call("new", facts);
		auto *slot = static_cast<Object *>(owner);
		check(slot != nullptr, "create slot");
		if (slot) {
			slot->call("use", root, "off", "off");
			check(world_resolution::live_slot(root) && claims(of).owns(SIZE), "full-size ordinary slot");
			slot->call("use", sub, "off", "off");
			check(!world_resolution::live_slot(root) && world_resolution::live_slot(sub), "retarget slot");
			slot->call("release");
			check(!world_resolution::live_slot(sub), "released slot");
		}
	}
	root->set_meta(world_resolution::DRAWING_SCALE, Vector3(0.85, 1, root->get_scaling_3d_mode()));
	check(claims(of).owns(SIZE), "clamped dispatcher decision");
	root->set_scaling_3d_scale(0.9f);
	check(claims(of).owns(SIZE) && !root->has_meta(world_resolution::DRAWING_SCALE), "external override retires resize callback");
	root->set_scaling_3d_scale(1);
	check(!claims(of).owns(SIZE), "no stale dispatcher claim");
	root->set_meta("_command_size_measurement", true);
	Ref<CommandDrawing> drawing;
	drawing.instantiate();
	check(world_resolution::measuring(root) && world_resolution::client_size(root) && !drawing->measure(root) &&
			drawing->report() == "calibration skipped", "refused calibration");
	root->remove_meta("_command_size_measurement");
	size_set = 0.85f;
	for (size_t i = 0; i < keeper.steps.size(); ++i) {
		if (adaptive::Graph::ladder[i].kind == SHADOW_DETAIL) {
			keeper.steps[i].down = true; // the step this check has always used (it was index 1)
			break;
		}
	}
	const auto output = root->get_size();
	check(world_resolution::restore_steady(root, mode_set, size_set) && !root->has_meta(world_resolution::DRAWING_SCALE) &&
			root->get_scaling_3d_scale() == world_resolution::bounded(output.x, output.y, 0.85f, keeper.world_floor),
			"restore native scale without claiming it");
	first->queue_free();
	second->queue_free();
	sub->queue_free();
	UtilityFunctions::print("STEADY_VIEW passed=", passed, " failed=", failed);
}
