// BAR native simulation core (GPL v2 or later). See worker_pool.h.
#include "barsim/worker_pool.h"

#include <chrono>

#if defined(__APPLE__)
#include <sys/sysctl.h>
#elif defined(__linux__)
#include <sched.h>
#include <cstdio>
#include <set>
#include <string>
#endif

namespace barsim {

namespace {

inline void Pause() {
#if defined(__aarch64__)
	__asm__ __volatile__("yield");
#elif defined(__x86_64__)
	__asm__ __volatile__("pause");
#endif
}

void JitterWait(uint32_t seed, size_t begin, int worker) {
	uint32_t x = seed ^ uint32_t(begin * 2654435761u) ^ (uint32_t(worker) << 13);
	x ^= x << 13; x ^= x >> 17; x ^= x << 5;
#if defined(_WIN32)
	// (a sleep of some microseconds is one of a clock tick here, up to 15 ms: a recording took hours)
	const auto end = std::chrono::steady_clock::now() + std::chrono::microseconds(x % 60);
	while (std::chrono::steady_clock::now() < end) Pause();
#else
	std::this_thread::sleep_for(std::chrono::microseconds(x % 60));
#endif
}

}  // namespace

void WorkerPool::SetThreads(int n) {
	if (n < 1) n = 1;
	if (n > 64) n = 64;
	if (n == threads_) return;
	if (!helpers_.empty()) {
		{
			std::lock_guard<std::mutex> lock(mutex_);
			quit_.store(true);
			generation_.fetch_add(1);
		}
		wake_.notify_all();
		for (std::thread& t : helpers_) t.join();
		helpers_.clear();
		quit_.store(false);
	}
	threads_ = n;
	for (int i = 1; i < n; ++i) helpers_.emplace_back([this, i] { Helper(i); });
}

void WorkerPool::Work(int worker) {
	for (;;) {
		const size_t begin = next_.fetch_add(block_, std::memory_order_relaxed);
		if (begin >= count_) return;
		if (jitter_ != 0) JitterWait(jitter_, begin, worker);
		call_(fn_, worker, begin, (count_ - begin < block_) ? count_ : begin + block_);
	}
}

void WorkerPool::RunJob(size_t count, size_t block, Call call, void* fn) {
	running_ = true;
	call_ = call;
	fn_ = fn;
	count_ = count;
	block_ = block < 1 ? 1 : block;
	next_.store(0, std::memory_order_relaxed);
	inside_.store(0, std::memory_order_release);           // open
	generation_.fetch_add(1);                              // (seq_cst: against asleep_ below)
	if (asleep_.load() > 0) {
		{ std::lock_guard<std::mutex> lock(mutex_); }
		wake_.notify_all();
	}
	Work(0);
	// closed to whoever has not begun; then only those at work are waited for
	inside_.fetch_or(kClosed, std::memory_order_acq_rel);
	// (awake while that is near, then asleep. A helper that is late has lost its core to
	// something else, and a yield is no help: it puts the caller behind every other
	// thread that wants one, on macOS at the lowest priority for a while, and the helper's
	// end goes unseen meanwhile: frames took five times as long as with one thread.)
	int spins = 0;
	while (inside_.load(std::memory_order_acquire) != kClosed && ++spins < 2000) Pause();
	if (inside_.load(std::memory_order_acquire) != kClosed) {
		std::unique_lock<std::mutex> lock(mutex_);
		if ((inside_.fetch_or(kWaited, std::memory_order_acq_rel) & ~kWaited) != kClosed)
			done_.wait(lock, [this] { return inside_.load(std::memory_order_acquire) == (kClosed | kWaited); });
	}
	running_ = false;
}

void WorkerPool::Helper(int worker) {
	uint32_t seen = generation_.load();
	if (seen != 0) seen--;                                 // (a job may be waiting already; a finished one is closed)
	for (;;) {
		// wait for a job: a short while awake (the next part of a frame is
		// near), then asleep
		int spins = 0;
		while (generation_.load(std::memory_order_acquire) == seen && spins < 1000) { Pause(); ++spins; }
		if (generation_.load() == seen) {
			std::unique_lock<std::mutex> lock(mutex_);
			asleep_.fetch_add(1);
			wake_.wait(lock, [&] { return generation_.load() != seen; });
			asleep_.fetch_sub(1);
		}
		// (in this order: the generation that says to quit comes after quit_, so it is
		// never taken for a job and slept after)
		seen = generation_.load();
		if (quit_.load()) return;
		// in, unless it is closed already
		uint32_t inside = inside_.load(std::memory_order_acquire);
		bool in = false;
		while ((inside & kClosed) == 0) {
			if (inside_.compare_exchange_weak(inside, inside + 1, std::memory_order_acq_rel)) { in = true; break; }
		}
		if (!in) continue;
		Work(worker);
		if (inside_.fetch_sub(1, std::memory_order_acq_rel) == (kClosed | kWaited) + 1) {
			{ std::lock_guard<std::mutex> lock(mutex_); }
			done_.notify_one();
		}
	}
}

int FastCores() {
	const int logical = int(std::thread::hardware_concurrency());
#if defined(__APPLE__)
	for (const char* name : {"hw.perflevel0.physicalcpu", "hw.physicalcpu"}) {
		int n = 0;
		size_t size = sizeof n;
		if (sysctlbyname(name, &n, &size, nullptr, 0) == 0 && n > 0) return n;
	}
#elif defined(__linux__)
	// the cores this process may use; of them those with the largest capacity (a
	// processor of one kind says nothing about that); threads of one core count once
	cpu_set_t may;
	CPU_ZERO(&may);
	if (sched_getaffinity(0, sizeof may, &may) == 0) {
		const auto number = [](const std::string& path, int fallback) {
			int n = fallback;
			if (std::FILE* f = std::fopen(path.c_str(), "r")) {
				if (std::fscanf(f, "%d", &n) != 1) n = fallback;
				std::fclose(f);
			}
			return n;
		};
		int best = -1;
		std::set<std::pair<int, int>> cores;
		for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
			if (!CPU_ISSET(cpu, &may)) continue;
			const std::string dir = "/sys/devices/system/cpu/cpu" + std::to_string(cpu);
			const int capacity = number(dir + "/cpu_capacity", 1024);
			if (capacity < best) continue;
			if (capacity > best) { best = capacity; cores.clear(); }
			cores.insert({number(dir + "/topology/physical_package_id", 0), number(dir + "/topology/core_id", cpu)});
		}
		if (!cores.empty()) return int(cores.size());
	}
#endif
	// (elsewhere two threads a core is the usual thing)
	return (logical <= 4) ? (logical < 1 ? 1 : logical) : logical / 2;
}

}  // namespace barsim
