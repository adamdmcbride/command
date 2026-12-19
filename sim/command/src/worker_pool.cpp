// Command native simulation core (GPL v2 or later). See worker_pool.h.
#include "commandsim/worker_pool.h"

#include <chrono>

namespace commandsim {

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
	std::this_thread::sleep_for(std::chrono::microseconds(x % 60));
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
	int spins = 0;
	while (inside_.load(std::memory_order_acquire) != kClosed) {
		if (++spins < 2000) Pause(); else std::this_thread::yield();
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
		if (quit_.load()) return;
		seen = generation_.load();
		// in, unless it is closed already
		uint32_t inside = inside_.load(std::memory_order_acquire);
		bool in = false;
		while ((inside & kClosed) == 0) {
			if (inside_.compare_exchange_weak(inside, inside + 1, std::memory_order_acq_rel)) { in = true; break; }
		}
		if (!in) continue;
		Work(worker);
		inside_.fetch_sub(1, std::memory_order_acq_rel);
	}
}

}  // namespace commandsim
