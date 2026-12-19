// Command native simulation core (GPL v2 or later).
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
// a helper the system has no core for costs nothing but its wake-up.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <thread>
#include <type_traits>
#include <vector>

namespace commandsim {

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
			if (count > 0) f(0, size_t(0), count);
			return;
		}
		RunJob(count, block, [](void* fn, int worker, size_t begin, size_t end) { (*static_cast<std::remove_reference_t<F>*>(fn))(worker, begin, end); }, const_cast<void*>(static_cast<const void*>(&f)));
	}

	// Tests: every block waits a random while first (0 = off).
	void SetJitter(uint32_t seed) { jitter_ = seed; }

private:
	using Call = void (*)(void* fn, int worker, size_t begin, size_t end);
	void RunJob(size_t count, size_t block, Call call, void* fn);
	void Work(int worker);
	void Helper(int worker);

	static constexpr uint32_t kClosed = 0x80000000u;

	int threads_ = 1;
	bool running_ = false;
	uint32_t jitter_ = 0;
	std::vector<std::thread> helpers_;

	// the job; written by the caller while `inside_` is closed and empty
	Call call_ = nullptr;
	void* fn_ = nullptr;
	size_t count_ = 0, block_ = 1;
	alignas(64) std::atomic<size_t> next_{0};
	alignas(64) std::atomic<uint32_t> inside_{kClosed};    // helpers at work; kClosed: no more may begin
	alignas(64) std::atomic<uint32_t> generation_{0};
	std::atomic<bool> quit_{false};
	std::atomic<int> asleep_{0};
	std::mutex mutex_;
	std::condition_variable wake_;
};

}  // namespace commandsim
