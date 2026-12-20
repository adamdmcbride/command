/**************************************************************************/
/*  low_priority.h                                                        */
/**************************************************************************/
/* Licensed under the MIT license, as the rest of Godot Engine.           */
/**************************************************************************/

#pragma once

#if defined(LINUXBSD_ENABLED) || defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

// While one of these lives, the thread that made it gives way to the others (the main thread most of all): background work such as compiling
// shaders and pipelines, which takes whole seconds on a small GPU's driver, must not make the frames wait for a core. Only this thread is
// changed (Linux: its nice value is 19), and it is put back at the end. Elsewhere it does nothing.
struct ScopedLowThreadPriority {
#if defined(LINUXBSD_ENABLED) || defined(__linux__)
	pid_t tid = 0;
	int before = 0;
	bool changed = false;

	ScopedLowThreadPriority() {
		tid = (pid_t)syscall(SYS_gettid);
		errno = 0;
		before = getpriority(PRIO_PROCESS, tid);
		if (errno == 0 && before < 19) {
			changed = setpriority(PRIO_PROCESS, tid, 19) == 0;
		}
	}
	~ScopedLowThreadPriority() {
		if (changed) {
			setpriority(PRIO_PROCESS, tid, before); // (may be refused without a privilege: then it stays low, which does no harm)
		}
	}
#endif
};
