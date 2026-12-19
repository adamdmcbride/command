// A thread of low priority that somebody has come to wait for: lifted to the priority
// of what the user sees, and let down again. The engine's threads keep the priority
// they began with. Knows no game.
#pragma once

#include <godot_cpp/classes/ref_counted.hpp>

#include <mutex>

namespace godot {

class ThreadLift : public RefCounted {
	GDCLASS(ThreadLift, RefCounted)

protected:
	static void _bind_methods();

public:
	~ThreadLift() override;
	// On the thread itself: it is the one meant from now on, until gone().
	void here();
	void gone();
	// From any thread. Answers whether it is lifted now (false where the system has no
	// such thing: Linux, where the engine's low priority is none either).
	bool lift(bool up);

private:
	void let_down();

	std::mutex mutex_;
	bool known_ = false;
	bool up_ = false;
#if defined(__APPLE__)
	void* thread_ = nullptr;
	void* override_ = nullptr;
#elif defined(_WIN32)
	void* thread_ = nullptr;
	int before_ = 0;
#endif
};

}  // namespace godot
