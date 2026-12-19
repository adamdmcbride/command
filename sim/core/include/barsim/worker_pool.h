// BAR native simulation core (GPL v2 or later).
//
// Helpers for the parts of a frame that are many independent computations: each
// item reads what no item writes and writes only what is its own, so it does not
// matter who computes it or when. Whatever such a part has to do in order (events,
// lists) it collects per worker and commits afterwards, in item order. Results
// never depend on the number of threads or on timing; with one thread nothing is
// started and the items run in a loop.
//
// No queues and no stealing: the items of one Run are handed out in blocks by a
// counter. The caller works too, and never waits for a helper that has not begun:
// a helper the system has no core for costs nothing but its wake-up, and one that
// loses its core in the middle of a block is waited for asleep.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <thread>
#include <type_traits>
#include <vector>

namespace barsim {

class WorkerPool {
public:
	WorkerPool() = default;
	~WorkerPool() { SetThreads(1); }
	WorkerPool(const WorkerPool&) = delete;
	WorkerPool& operator=(const WorkerPool&) = delete;

	// The caller's thread and n - 1 more. Not while a Run is under way.
	void SetThreads(int n);
	int Threads() const { return threads_; }

	// f(worker, begin, end) for blocks of [0, count); worker is 0 (the caller) to
	// Threads() - 1, and no two blocks run at once with the same one. Below
	// `minimum` items (or inside another Run) the caller does all of it.
	template <typename F>
	void Run(size_t count, size_t block, size_t minimum, F&& f) {
		if (threads_ == 1 || count < minimum || running_) {
			if (count == 0) return;
			if (clock_ == nullptr || count < minimum || running_) { f(0, size_t(0), count); return; }
			running_ = true;
			const double since = clock_();
			f(0, size_t(0), count);
			shared_ += clock_() - since;
			running_ = false;
			return;
		}
		RunJob(count, block, [](void* fn, int worker, size_t begin, size_t end) { (*static_cast<std::remove_reference_t<F>*>(fn))(worker, begin, end); }, const_cast<void*>(static_cast<const void*>(&f)));
	}

	// Measurements on a busy machine: with one thread, what of the work more would have
	// shared, by this clock (barsim_run --scale).
	void SetClock(double (*clock)()) { clock_ = clock; }
	double Shared() const { return shared_; }
	// Would work be shared out (or is it being measured as if)?
	bool Shares() const { return threads_ > 1 || clock_ != nullptr; }

	// Tests: every block waits a random while first (0 = off).
	void SetJitter(uint32_t seed) { jitter_ = seed; }

private:
	using Call = void (*)(void* fn, int worker, size_t begin, size_t end);
	void RunJob(size_t count, size_t block, Call call, void* fn);
	void Work(int worker);
	void Helper(int worker);

	static constexpr uint32_t kClosed = 0x80000000u, kWaited = 0x40000000u;

	int threads_ = 1;
	bool running_ = false;
	uint32_t jitter_ = 0;
	double (*clock_)() = nullptr;
	double shared_ = 0.0;
	std::vector<std::thread> helpers_;

	// the job; written by the caller while `inside_` is closed and empty
	Call call_ = nullptr;
	void* fn_ = nullptr;
	size_t count_ = 0, block_ = 1;
	alignas(64) std::atomic<size_t> next_{0};
	alignas(64) std::atomic<uint32_t> inside_{kClosed};    // helpers at work; kClosed: no more may begin; kWaited: the caller sleeps until they are done
	alignas(64) std::atomic<uint32_t> generation_{0};
	std::atomic<bool> quit_{false};
	std::atomic<int> asleep_{0};
	std::mutex mutex_;
	std::condition_variable wake_, done_;
};

// How many threads a match's steps are to have (Sim::SetThreads), by rule: the fast
// cores without one for the host's main thread and one for its drawing; 4 at most
// (what does not divide is most of a step by then) and 1 where nothing is left. The
// step's own thread is one of them: a Raspberry Pi has 4 cores and gets 2. A result
// never depends on it.
constexpr int StepThreadsFor(int fastCores) { return fastCores <= 3 ? 1 : (fastCores >= 6 ? 4 : fastCores - 2); }
// Physical cores of the fastest kind this process may run on; at least 1. Asks the
// system: call it once.
int FastCores();

}  // namespace barsim
