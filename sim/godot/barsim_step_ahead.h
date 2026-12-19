// BAR native simulation, Godot binding. Follows Recoil's rules (GPL v2 or later).
//
// One simulation step on a thread of its own while the main thread draws. The
// step is the same function the main thread calls, run from its beginning to
// its end with nothing else let near the simulation: everything in the binding
// reaches it through SettledPtr, which waits for a step that is under way. So
// orders, reads and hashes only ever meet the state between two steps, and
// what is simulated does not depend on when the step ran.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>

namespace barsim_godot {

class StepAhead {
public:
	StepAhead();
	~StepAhead();
	StepAhead(const StepAhead&) = delete;
	StepAhead& operator=(const StepAhead&) = delete;

	// Runs `work` on the thread. Waits first for the one before it.
	void Begin(std::function<void()> work);
	// Waits until it is done. Returns at once when there is none, and on the
	// thread itself.
	void Settle() const {
		if (busy_.load(std::memory_order_acquire) && !on_thread()) wait();
	}
	// Whether somebody waits for it: work of several steps ends after the one it is at.
	bool Hurried() const { return hurried_.load(std::memory_order_acquire); }
	// The work under way was `more` steps more than one (called by it).
	void CountSteps(uint64_t more) { steps_ += more; }
	bool Busy() const { return busy_.load(std::memory_order_acquire); }
	// Counts who may have changed what a step left (SettledPtr): what was made of
	// it right after the step holds while this stands still. Main thread only.
	void Touch() const { if (!on_thread()) ++touches_; }
	uint64_t Touches() const { return touches_; }
	uint64_t WaitedUsec() const { return waited_usec_; }
	uint64_t WorkedUsec() const { return worked_usec_; }
	uint64_t Steps() const { return steps_; }

private:
	static bool on_thread();
	void wait() const;
	void run();
	static void* entry(void* self);

	std::function<void()> work_;
	mutable std::mutex mutex_;
	mutable std::condition_variable changed_;
	std::atomic<bool> busy_{false};
	mutable std::atomic<bool> hurried_{false};
	bool quit_ = false, started_ = false;
	mutable uint64_t waited_usec_ = 0, touches_ = 0;
	uint64_t worked_usec_ = 0, steps_ = 0;
	struct Thread;
	std::unique_ptr<Thread> thread_;
};

// A unique_ptr that is not looked into while a step is under way. Whoever may
// change what it holds (a pointer to something not const) is counted.
template <class T>
class SettledPtr {
public:
	explicit SettledPtr(const StepAhead& ahead) : ahead_(&ahead) {}
	T* get() { ahead_->Settle(); ahead_->Touch(); return held_.get(); }
	const T* get() const { return quiet(); }
	T* operator->() { return get(); }
	const T* operator->() const { return quiet(); }
	T& operator*() { return *get(); }
	const T& operator*() const { return *quiet(); }
	// For who reads through what is not const, or takes what is no part of the state (events).
	T* quiet() const { ahead_->Settle(); return held_.get(); }
	explicit operator bool() const { return quiet() != nullptr; }
	bool operator==(std::nullptr_t) const { return quiet() == nullptr; }
	bool operator!=(std::nullptr_t) const { return quiet() != nullptr; }
	SettledPtr& operator=(std::unique_ptr<T> other) { ahead_->Settle(); ahead_->Touch(); held_ = Held(other.release(), Owner{true}); return *this; }
	void reset() { ahead_->Settle(); ahead_->Touch(); held_.reset(); }
	// Holds what someone else owns and keeps alive while it is held (the runner's
	// simulation of a watched match, barsim_recoil_watch.h); reset() lets go of it.
	void borrow(T* other) { ahead_->Settle(); ahead_->Touch(); held_ = Held(other, Owner{false}); }
	bool borrowed() const { return held_ != nullptr && !held_.get_deleter().owns; }
	// Whether there is one at all, without waiting.
	bool held() const { return held_ != nullptr; }
	// For what a step never changes, or reads on purpose between two of them.
	T* unsettled() const { return held_.get(); }

private:
	struct Owner {
		bool owns = true;
		void operator()(T* p) const { if (owns) delete p; }
	};
	using Held = std::unique_ptr<T, Owner>;
	const StepAhead* ahead_;
	Held held_;
};

}  // namespace barsim_godot
