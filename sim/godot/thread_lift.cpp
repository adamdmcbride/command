// See thread_lift.h.
#include "thread_lift.h"

#include <godot_cpp/core/class_db.hpp>

#if defined(__APPLE__)
#include <pthread.h>
#include <pthread/qos.h>
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace godot {

void ThreadLift::_bind_methods() {
	ClassDB::bind_method(D_METHOD("here"), &ThreadLift::here);
	ClassDB::bind_method(D_METHOD("gone"), &ThreadLift::gone);
	ClassDB::bind_method(D_METHOD("lift", "up"), &ThreadLift::lift);
}

ThreadLift::~ThreadLift() { gone(); }

void ThreadLift::here() {
	gone();
	const std::lock_guard<std::mutex> lock(mutex_);
#if defined(__APPLE__)
	thread_ = pthread_self();
	known_ = true;
#elif defined(_WIN32)
	thread_ = OpenThread(THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION, FALSE, GetCurrentThreadId());
	known_ = thread_ != nullptr;
	if (known_) before_ = GetThreadPriority(thread_);
#endif
}

void ThreadLift::gone() {
	const std::lock_guard<std::mutex> lock(mutex_);
	let_down();
#if defined(_WIN32)
	if (thread_ != nullptr) CloseHandle(thread_);
	thread_ = nullptr;
#endif
	known_ = false;
}

void ThreadLift::let_down() {
	if (!up_) return;
	up_ = false;
#if defined(__APPLE__)
	pthread_override_qos_class_end_np(static_cast<pthread_override_t>(override_));
	override_ = nullptr;
#elif defined(_WIN32)
	SetThreadPriority(thread_, before_);
#endif
}

bool ThreadLift::lift(bool up) {
	const std::lock_guard<std::mutex> lock(mutex_);
	if (!known_ || up == up_) return up_;
	if (!up) {
		let_down();
		return false;
	}
#if defined(__APPLE__)
	// (below what draws and steps, which are "user interactive", and below what the
	// user started)
	override_ = pthread_override_qos_class_start_np(static_cast<pthread_t>(thread_), QOS_CLASS_DEFAULT, 0);
	up_ = override_ != nullptr;
#elif defined(_WIN32)
	up_ = SetThreadPriority(thread_, THREAD_PRIORITY_NORMAL) != 0;
#endif
	return up_;
}

}  // namespace godot
