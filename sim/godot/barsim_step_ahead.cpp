// BAR native simulation, Godot binding. Follows Recoil's rules (GPL v2 or later).
#include "barsim_step_ahead.h"

#include <chrono>

#if defined(__APPLE__) || defined(__unix__)
#include <pthread.h>
#define BARSIM_PTHREAD 1
#else
#include <thread>
#endif
#ifdef __APPLE__
#include <pthread/qos.h>
#endif

namespace barsim_godot {

namespace {

thread_local bool is_step_thread = false;

uint64_t now_usec() {
	return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

}  // namespace

struct StepAhead::Thread {
#ifdef BARSIM_PTHREAD
	pthread_t handle{};
#else
	std::thread handle;
#endif
};

bool StepAhead::on_thread() { return is_step_thread; }

void* StepAhead::entry(void* self) {
	is_step_thread = true;
#ifdef __APPLE__
	pthread_setname_np("barsim step");
	pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#endif
	static_cast<StepAhead*>(self)->run();
	return nullptr;
}

void StepAhead::run() {
	for (;;) {
		std::unique_lock<std::mutex> lock(mutex_);
		changed_.wait(lock, [this] { return quit_ || busy_.load(); });
		if (!busy_.load()) return;             // (asked to stop, nothing left to do)
		lock.unlock();
		const uint64_t began = now_usec();
		work_();
		const uint64_t took = now_usec() - began;
		lock.lock();
		worked_usec_ += took;
		++steps_;
		busy_.store(false, std::memory_order_release);
		changed_.notify_all();
	}
}

void StepAhead::Begin(std::function<void()> work) {
	Settle();
	std::unique_lock<std::mutex> lock(mutex_);
	work_ = std::move(work);
	if (!started_) {
		thread_ = std::make_unique<Thread>();
#ifdef BARSIM_PTHREAD
		// a step (paths, Lua) may go as deep as it does on the main thread
		pthread_attr_t attr;
		pthread_attr_init(&attr);
		pthread_attr_setstacksize(&attr, size_t(16) << 20);
		started_ = pthread_create(&thread_->handle, &attr, &StepAhead::entry, this) == 0;
		pthread_attr_destroy(&attr);
#else
		thread_->handle = std::thread([this] { entry(this); });
		started_ = true;
#endif
	}
	if (!started_) {
		lock.unlock();
		work_();                               // no thread to be had: here, then
		return;
	}
	hurried_.store(false, std::memory_order_release);
	busy_.store(true, std::memory_order_release);
	changed_.notify_all();
}

void StepAhead::wait() const {
	const uint64_t began = now_usec();
	hurried_.store(true, std::memory_order_release);
	std::unique_lock<std::mutex> lock(mutex_);
	changed_.wait(lock, [this] { return !busy_.load(); });
	waited_usec_ += now_usec() - began;
}

StepAhead::StepAhead() = default;

StepAhead::~StepAhead() {
	if (!started_) return;
	{
		std::unique_lock<std::mutex> lock(mutex_);
		quit_ = true;
		changed_.notify_all();
	}
#ifdef BARSIM_PTHREAD
	pthread_join(thread_->handle, nullptr);
#else
	thread_->handle.join();
#endif
}

}  // namespace barsim_godot
