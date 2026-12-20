// Private windowed test. Relink in place of command_steady.o as in graph_live.cpp.
// Emit real Godot signals without synthesizing hardware devices or changing OS focus.
#define command_frame ordinary_frame
#include "../binding/command_steady.cpp"
#undef command_frame

void command_frame() {
	static bool finished = false;
	if (finished) return;
	static int stage = 0, stable = 0, cap = 0;
	static uint64_t before = 0;
	auto *scene = tree();
	auto *window = scene ? scene->get_root() : nullptr;
	if (stage == 0) {
		ordinary_frame();
		if (!window || !window->get_camera_3d() || idle || !continuity.ready() || keeper.calls < 20) {
			stable = 0;
			return;
		}
		if (++stable < 8) return;
		cap = Engine::get_singleton()->get_max_fps();
		before = keeper.calls;
		++stage;
		return;
	}
	if (stage == 1) window->emit_signal("focus_exited");
	if (stage == 3) window->emit_signal("focus_entered");
	if (stage == 5) {
		Input::get_singleton()->emit_signal("joy_connection_changed", 0, false);
		Input::get_singleton()->emit_signal("joy_connection_changed", 0, true);
	}
	if (stage == 7) {
		window->emit_signal("focus_exited");
		window->emit_signal("focus_entered");
	}
	const bool paused = stage <= 2;
	const bool restart = stage == 3 || stage == 5 || stage == 7;
	const bool blocked = !continuity.ready();
	ordinary_frame();
	const bool reset = keeper.last == adaptive::Graph::Decision::Reconcile;
	const bool ok = blocked == (paused || restart) && Engine::get_singleton()->get_max_fps() == cap &&
			(paused ? idle && String(idle) == "unfocused" && keeper.calls == before :
					!idle && continuity.ready() && keeper.calls == before + 1 && reset == restart);
	if (!ok || stage == 8) {
		finished = true;
		UtilityFunctions::print(ok ? "GRAPH_CONTINUITY_PASS" : "GRAPH_CONTINUITY_FAIL", " stage=", stage,
				" calls=", keeper.calls, " cap=", cap, " blocked=", blocked, " reconcile=", reset);
		scene->quit(ok ? 0 : 1);
	}
	before = keeper.calls;
	++stage;
}
