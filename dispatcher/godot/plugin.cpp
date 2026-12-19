// The dispatcher's plugin for Godot: class JobDispatcher (say, frame), and DispatcherGround, the one job of its own
// (slopes of the ground on the processor's threads, through Godot's WorkerThreadPool; the graphics chip's version
// is godot/foundation/dispatcher_ground_v1.gd).
#include "dispatcher.h"

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/classes/worker_thread_pool.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>

#include <cmath>

using namespace godot;

namespace dispatcher_plugin {

class JobDispatcher : public RefCounted {
	GDCLASS(JobDispatcher, RefCounted)
	::Dispatcher *core = dispatcher_new();

protected:
	static void _bind_methods() {
		ClassDB::bind_method(D_METHOD("say", "lines"), &JobDispatcher::say);
		ClassDB::bind_method(D_METHOD("frame", "cpu_ms", "gpu_ms", "target_ms", "can_switch"), &JobDispatcher::frame);
	}

public:
	~JobDispatcher() { dispatcher_free(core); }
	String say(const String &lines) { return String::utf8(dispatcher_say(core, lines.utf8().get_data())); }
	bool frame(float cpu_ms, float gpu_ms, float target_ms, bool can_switch) { return dispatcher_frame(core, cpu_ms, gpu_ms, target_ms, can_switch) != 0; }
};

class DispatcherGround : public RefCounted {
	GDCLASS(DispatcherGround, RefCounted)
	const float *from = nullptr;
	uint8_t *to = nullptr;
	int side = 0;
	float cell = 1;

protected:
	static void _bind_methods() { ClassDB::bind_method(D_METHOD("slopes", "heights", "side", "cell"), &DispatcherGround::slopes); }

public:
	void row(int y) {
		for (int x = 0; x < side; x++) {
			auto h = [&](int i, int j) { return from[(j < 0 ? 0 : j >= side ? side - 1 : j) * side + (i < 0 ? 0 : i >= side ? side - 1 : i)]; };
			float a = h(x - 1, y) - h(x + 1, y), b = h(x, y - 1) - h(x, y + 1), c = 2 * cell, n = 1 / std::sqrt(a * a + b * b + c * c);
			uint8_t *p = to + (size_t(y) * side + x) * 4;
			p[0] = uint8_t((a * n * 0.5f + 0.5f) * 255 + 0.5f);
			p[1] = uint8_t((c * n * 0.5f + 0.5f) * 255 + 0.5f);
			p[2] = uint8_t((b * n * 0.5f + 0.5f) * 255 + 0.5f);
			p[3] = 255;
		}
	}
	// The slopes (a normal in RGBA8) of side x side heights, rows shared out over the engine's threads.
	PackedByteArray slopes(const PackedFloat32Array &heights, int p_side, float p_cell) {
		PackedByteArray out;
		if (p_side < 1 || p_side > 16384 || heights.size() != int64_t(p_side) * p_side) return out;
		out.resize(int64_t(p_side) * p_side * 4);
		from = heights.ptr(); to = out.ptrw(); side = p_side; cell = p_cell;
		WorkerThreadPool *pool = WorkerThreadPool::get_singleton();
		int64_t group = pool->add_group_task(callable_mp(this, &DispatcherGround::row), side, -1, true);
		pool->wait_for_group_task_completion(group);
		return out;
	}
};

static void start(ModuleInitializationLevel level) {
	if (level != MODULE_INITIALIZATION_LEVEL_SCENE) return;
	GDREGISTER_CLASS(JobDispatcher);
	GDREGISTER_CLASS(DispatcherGround);
}
static void stop(ModuleInitializationLevel) {}

}  // namespace dispatcher_plugin

extern "C" GDExtensionBool GDE_EXPORT dispatcher_library_init(GDExtensionInterfaceGetProcAddress get, GDExtensionClassLibraryPtr library, GDExtensionInitialization *r) {
	GDExtensionBinding::InitObject init(get, library, r);
	init.register_initializer(dispatcher_plugin::start);
	init.register_terminator(dispatcher_plugin::stop);
	init.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
	return init.init();
}
