// Who draws each part of the picture on this machine: ../../dispatcher, the same core as Command's.
#pragma once
#include "adaptive_graph.h"
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/window.hpp>

#include <vector>

struct Dispatcher;

class CommandDrawing : public godot::RefCounted {
	GDCLASS(CommandDrawing, godot::RefCounted);

	Dispatcher *core;
	int way = -1; // the one being timed; -1: not timing
	uint64_t target = 0;
	int64_t trial = 0;
	bool was_settled = false;
	const char *measurement_status = nullptr;
	godot::Vector2i output_at_start;
	int waited = 0;
	std::vector<double> times, costs;
	adaptive::Graph::Trial before;
	int64_t settled_taken = 0;
	int64_t last_sample = 0;
	int applied_way = 0;
	std::vector<double> transfers;
	double handoff_ms = 0;
	godot::RID measuring_target;
	godot::Vector2i calibrated;
	godot::String note;
	bool native_trial = false;
	void identify(godot::Vector2i size);
	void end_native();
	void save();
	godot::Viewport::Scaling3DMode mode = godot::Viewport::SCALING_3D_MODE_BILINEAR; // what the game had
	float scale = 1;
	bool put(godot::Viewport *to, int which);
	void finish(bool completed);
	godot::String decided();

protected:
	static void _bind_methods();

public:
	// Inspect the frame callback's graph without starting a dispatcher or a measurement.
	static godot::Dictionary graph();
	static godot::Dictionary capabilities(godot::Vector2i size);
	static godot::Variant match_frame(godot::Node *owner, double target_ms, int64_t revision);
	static godot::Variant match_tasks(godot::Node *owner, double target_ms, int64_t revision, const godot::Dictionary &allowed);
	static godot::Dictionary device_graph();
	static godot::Viewport::Scaling3DMode route(godot::Viewport *view, float scale);
	// Viewport::SCALING_3D_MODE_SGSR (Snapdragon GSR 1) in our Godot 4.8 fork. godot-cpp made from an
	// older extension_api.json has no name for it, so the engine is asked whether it has the mode.
	static constexpr godot::Viewport::Scaling3DMode SGSR = godot::Viewport::Scaling3DMode(7);
	static bool has_sgsr();
	static void release_route(godot::Viewport *view);
	CommandDrawing();
	~CommandDrawing() override;
	// What every machine is measured for, in the core's words; answers in lines.
	godot::String say(const godot::String &lines);
	// Draws with what was decided here, if anything was measured.
	void settle(godot::Viewport *to);
	// Once a frame until it is false: times each way in turn, then keeps what it found and puts all back.
	bool measure(godot::Viewport *to);
	godot::String report();
};
