// One way to share work out, for all the graphics.
#pragma once
#include <cstdint>
#include <functional>

#include <godot_cpp/classes/worker_thread_pool.hpp>

namespace command {
using namespace godot;

// Runs work(0..count-1) on the engine's threads; small jobs stay on this one.
inline void share_out(int count, int at_least, const std::function<void(int)> &work) {
	if (count < at_least) {
		for (int i = 0; i < count; i++) {
			work(i);
		}
		return;
	}
	WorkerThreadPool *pool = WorkerThreadPool::get_singleton();
	int64_t id = pool->add_native_group_task([](void *w, uint32_t i) { (*(const std::function<void(int)> *)w)(int(i)); }, (void *)&work, count, -1, true);
	pool->wait_for_group_task_completion(id);
}
} // namespace command
