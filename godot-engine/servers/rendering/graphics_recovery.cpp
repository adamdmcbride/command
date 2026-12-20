/**************************************************************************/
/*  graphics_recovery.cpp                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "graphics_recovery.h"

#include "core/config/project_settings.h"
#include "core/io/config_file.h"
#include "core/os/os.h"
#include "core/os/thread.h"
#include "core/templates/safe_refcount.h"
#include "core/version.h"
#include "servers/rendering/rendering_server.h"

#include <cstdio>
#include <cstdlib>

#ifdef WINDOWS_ENABLED
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <signal.h>
#include <unistd.h>

#include <cerrno>
#endif

namespace {

constexpr const char *PATH = "user://graphics_recovery.cfg";
constexpr int GOOD_FRAMES = 30;
constexpr int MOST_RESTARTS = 3;
constexpr int WINDOW_FAILURES = 120;
constexpr uint64_t STEADY_USEC = 300 * 1000000ull; // Played this long: the next failure is a new one.

struct State {
	bool enabled = false;
	int step = 0;
	int good = -1; // The simplest-numbered step last seen working.
	int deaths = 0;
	bool rays = true;
	String build;
	String driver;
	String why;
	String base_method;
	bool started = false;
	bool steady = false;
	int window_failures = 0;
	bool window_worked = false;
	uint64_t good_at = 0;
	String fault;
	int fault_frame = 0;
	int fault_below = 99;
	int frames = 0;
	List<String> arguments;
	bool dropped = false; // The saved choice, in this start.
	String cwd;
} state;

SafeNumeric<uint32_t> beats;
SafeFlag start_done;
SafeFlag leaving;
Thread watchdog;
int hang_seconds = 120;

int64_t own_pid() {
	return OS::get_singleton()->get_process_id();
}

bool is_alive(int64_t p_pid) {
#ifdef WINDOWS_ENABLED
	HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, (DWORD)p_pid);
	if (process == nullptr) {
		return false;
	}
	DWORD code = 0;
	const bool alive = GetExitCodeProcess(process, &code) && code == STILL_ACTIVE;
	CloseHandle(process);
	return alive;
#else
	return kill((pid_t)p_pid, 0) == 0 || errno == EPERM;
#endif
}

void save(int64_t p_starting) {
	Ref<ConfigFile> file;
	file.instantiate();
	file->set_value("graphics", "step", state.step);
	file->set_value("graphics", "good", state.good);
	file->set_value("graphics", "deaths", state.deaths);
	file->set_value("graphics", "rays", state.rays);
	file->set_value("graphics", "build", state.build);
	file->set_value("graphics", "driver", state.driver);
	file->set_value("graphics", "why", state.why);
	file->set_value("graphics", "starting", p_starting);
	file->save(PATH);
}

int next_step() {
	int step = state.step + 1;
	if (step == GraphicsRecovery::STEP_NO_RAYS && !state.rays) {
		step++;
	}
	if (step <= GraphicsRecovery::STEP_MOBILE && step != GraphicsRecovery::STEP_NO_RAYS && state.base_method != "forward_plus") {
		step = GraphicsRecovery::STEP_COMPATIBILITY;
	}
	if (step >= GraphicsRecovery::STEP_MAX || (step == GraphicsRecovery::STEP_COMPATIBILITY && state.base_method == "gl_compatibility")) {
		return -1;
	}
	return step;
}

bool simpler(const String &p_why) {
	const int step = next_step();
	if (step < 0) {
		return false;
	}
	state.step = step;
	state.why = p_why;
	state.driver = String();
	state.deaths = 0;
	return true;
}

void leave_now(int p_code) {
	fflush(stdout);
	fflush(stderr);
#ifdef WINDOWS_ENABLED
	TerminateProcess(GetCurrentProcess(), p_code);
#else
	_exit(p_code);
#endif
}

void watch(void *) {
	uint32_t seen = 0;
	int still = 0;
	// (seconds counted one by one: a computer that slept in between was not hanging)
	while (!start_done.is_set()) {
		OS::get_singleton()->delay_usec(1000000);
		const uint32_t now = beats.get();
		still = now == seen ? still + 1 : 0;
		seen = now;
		if (still >= hang_seconds && !start_done.is_set()) {
			GraphicsRecovery::device_lost("hang");
			return;
		}
	}
}

String driver_stamp() {
	String text = RenderingServer::get_singleton()->get_video_adapter_name();
	for (const String &part : OS::get_singleton()->get_video_adapter_driver_info()) {
		text += "|" + part;
	}
	return text;
}

// The saved renderer and driver, where they are not what the engine takes by itself ("": none). Their keys in `r_keys`.
String saved_choice(Ref<ConfigFile> &r_file, String &r_path, Vector<String> &r_keys) {
	r_path = GLOBAL_GET("application/config/project_settings_override");
	r_file.instantiate();
	if (r_path.is_empty() || bool(GLOBAL_GET("application/config/disable_project_settings_override")) || r_file->load(r_path) != OK || !r_file->has_section("rendering")) {
		return String();
	}
	String told;
	for (const String &key : r_file->get_section_keys("rendering")) {
		if (!key.begins_with("renderer/rendering_method") && !key.begins_with("rendering_device/driver") && !key.begins_with("gl_compatibility/driver")) {
			continue;
		}
		r_keys.push_back(key);
		const String value = r_file->get_value("rendering", key);
		if (value != "forward_plus" && value != GraphicsRecovery::get_usual_driver()) {
			told += (told.is_empty() ? "" : " ") + value;
		}
	}
	return told;
}

} // namespace

String GraphicsRecovery::get_usual_driver() {
#if defined(METAL_ENABLED) && defined(__aarch64__)
	return "metal";
#elif defined(VULKAN_ENABLED)
	return "vulkan";
#elif defined(D3D12_ENABLED)
	return "d3d12";
#elif defined(METAL_ENABLED)
	return "metal";
#else
	return String();
#endif
}

bool GraphicsRecovery::is_saved_choice_dropped() {
	return state.dropped;
}

bool GraphicsRecovery::forget_saved_choice() {
	Ref<ConfigFile> file;
	String path;
	Vector<String> keys;
	const String told = saved_choice(file, path, keys);
	if (told.is_empty()) {
		return false;
	}
	for (const String &key : keys) {
		file->erase_section_key("rendering", key);
	}
	if (file->save(path) != OK) {
		return false; // (it would be there again at the next start)
	}
	OS::get_singleton()->set_environment("GODOT_GRAPHICS_FORGOT", told);
	print_line(vformat("Graphics recovery: the saved choice (%s) did not work and is forgotten.", told));
	return true;
}

void GraphicsRecovery::remember_command_line(int p_argc, char *p_argv[]) {
	state.arguments.clear();
	for (int i = 0; i < p_argc; i++) {
		state.arguments.push_back(String::utf8(p_argv[i]));
	}
	state.cwd = OS::get_singleton()->get_cwd();
}

void GraphicsRecovery::begin(String &r_rendering_method, const String &p_rendering_driver, bool p_enabled) {
	OS *os = OS::get_singleton();
	const bool restarted = os->get_environment("GODOT_GRAPHICS_RESTARTS").to_int() > 0;
	os->set_environment("GODOT_GRAPHICS_RECOVERED", "");
	if (!restarted) {
		os->set_environment("GODOT_GRAPHICS_FORGOT", "");
	}
	// (a renderer asked for on the command line is what it is to be, whatever happens)
	if (!p_enabled || !r_rendering_method.is_empty() || !p_rendering_driver.is_empty() || os->get_environment("GODOT_GRAPHICS_RECOVERY") == "off") {
		return;
	}
	state.enabled = true;
	hang_seconds = MAX(5, (int)GLOBAL_GET("application/run/graphics_recovery_hang_seconds"));
	state.base_method = GLOBAL_GET("rendering/renderer/rendering_method");
	state.build = String(GODOT_VERSION_FULL_BUILD) + "|" + String(GODOT_VERSION_HASH) + "|" + String(GLOBAL_GET("application/config/version"));
	const PackedStringArray fault = os->get_environment("GODOT_GRAPHICS_FAULT").split(":", false);
	if (!fault.is_empty()) {
		state.fault = fault[0];
		state.fault_frame = fault.size() > 1 ? fault[1].to_int() : 1;
		state.fault_below = fault.size() > 2 ? fault[2].to_int() : 99;
	}

	Ref<ConfigFile> file;
	file.instantiate();
	bool told = restarted;
	if (file->load(PATH) == OK && String(file->get_value("graphics", "build", "")) == state.build) {
		state.step = CLAMP((int)file->get_value("graphics", "step", 0), 0, STEP_MAX - 1);
		state.good = file->get_value("graphics", "good", -1);
		state.deaths = file->get_value("graphics", "deaths", 0);
		state.rays = file->get_value("graphics", "rays", true);
		state.driver = file->get_value("graphics", "driver", "");
		state.why = file->get_value("graphics", "why", "");
		const int64_t starting = file->get_value("graphics", "starting", 0);
		if (starting > 0 && starting != own_pid() && !is_alive(starting)) {
			state.deaths++;
			if (state.good != state.step || state.deaths >= 2) {
				// (a saved choice is the first thing to go, before anything gets simpler)
				if (forget_saved_choice()) {
					state.dropped = true;
					state.good = -1;
					state.deaths = 0;
				} else {
					told = simpler("start") || told;
				}
			}
		}
	}
	if (state.step >= STEP_COMPATIBILITY) {
		r_rendering_method = "gl_compatibility";
	} else if (state.step == STEP_MOBILE && state.base_method == "forward_plus") {
		r_rendering_method = "mobile";
	}
	if (!are_rays_allowed()) {
		os->set_environment("GODOT_MTL_RAY_QUERY", "0");
	}
	os->set_environment("GODOT_GRAPHICS_STEP", itos(state.step));
	if (state.step > 0) {
		if (told) {
			os->set_environment("GODOT_GRAPHICS_RECOVERED", state.why);
		}
		print_line(vformat("Graphics recovery: step %d (%s)%s.", state.step, state.why, restarted ? ", started again" : ""));
	}
	save(own_pid());
	if (state.fault == "crash" && state.step < state.fault_below) {
		leave_now(139);
	}
	watchdog.start(watch, nullptr);
}

bool GraphicsRecovery::are_rays_allowed() {
	return state.step < STEP_NO_RAYS;
}

void GraphicsRecovery::set_device_has_rays(bool p_has_rays) {
	if (state.enabled && are_rays_allowed()) {
		state.rays = p_has_rays;
	}
}

void GraphicsRecovery::alive() {
	beats.increment();
}

void GraphicsRecovery::frame_drawn() {
	if (!state.enabled) {
		return;
	}
	state.frames++;
	if (!state.fault.is_empty() && state.frames >= state.fault_frame && state.step < state.fault_below) {
		if (state.fault == "lost") {
			device_lost("lost");
		} else if (state.fault == "hang") {
			while (true) {
				OS::get_singleton()->delay_usec(1000000);
			}
		}
	}
	// (frames drawn to a window that has shown none of them are no sign of a start that worked)
	if (!state.started && state.frames >= GOOD_FRAMES && (state.window_worked || state.window_failures == 0)) {
		state.started = true;
		state.good_at = OS::get_singleton()->get_ticks_usec();
		start_done.set();
		state.good = state.step;
		state.deaths = 0;
		if (state.step > 0) {
			const String driver = driver_stamp();
			if (!state.driver.is_empty() && state.driver != driver) {
				// Another card or driver: the next start is a normal one.
				const int step = state.step;
				state.step = 0;
				state.good = -1;
				state.driver = String();
				save(0);
				state.step = step;
				return;
			}
			state.driver = driver;
		}
		save(0);
	} else if (state.started && !state.steady && OS::get_singleton()->get_ticks_usec() - state.good_at > STEADY_USEC) {
		state.steady = true;
		OS::get_singleton()->set_environment("GODOT_GRAPHICS_RESTARTS", "0");
	}
}

bool GraphicsRecovery::is_window_fault_wanted() {
	return state.enabled && state.fault == "window" && state.step < state.fault_below;
}

// A window may have no swap chain for good reasons once it has had one (it is minimized).
void GraphicsRecovery::swap_chain_prepared(bool p_ok) {
	if (!state.enabled || state.window_worked) {
		return;
	}
	if (p_ok) {
		state.window_worked = true;
	} else if (++state.window_failures >= WINDOW_FAILURES) {
		device_lost("window");
	}
}

void GraphicsRecovery::device_lost(const char *p_why) {
	if (!state.enabled) {
		return;
	}
	static SafeFlag once;
	if (once.is_set()) {
		// (another thread is at it: this one must not go on with a dead card)
		while (true) {
			OS::get_singleton()->delay_usec(1000000);
		}
	}
	once.set();
	OS *os = OS::get_singleton();
	const int restarts = os->get_environment("GODOT_GRAPHICS_RESTARTS").to_int() + 1;
	fprintf(stderr, "Graphics recovery: %s at step %d, frame %d.\n", p_why, state.step, state.frames);
	// (before any picture was drawn, a saved choice is the first thing to go)
	const bool can = restarts <= MOST_RESTARTS && ((!state.started && forget_saved_choice()) || simpler(p_why));
	if (can) {
		save(0);
		os->set_environment("GODOT_GRAPHICS_RESTARTS", itos(restarts));
		os->set_environment("GODOT_GRAPHICS_LOST_PID", itos(own_pid()));
		os->set_cwd(state.cwd);
		if (os->create_process(os->get_executable_path(), state.arguments) == OK) {
			leave_now(0);
		}
	}
	save(0);
	if (Thread::is_main_thread() && os->get_environment("GODOT_GRAPHICS_NO_ALERT").is_empty()) {
		os->alert("The graphics card stopped working. Please restart the computer, or update the graphics driver, and try again.", "Graphics");
	}
	leave_now(1);
}

void GraphicsRecovery::end() {
	if (!state.enabled) {
		return;
	}
	start_done.set();
	if (!state.started) {
		save(0); // (quit by itself before thirty frames: nothing failed)
	}
	if (watchdog.is_started()) {
		watchdog.wait_to_finish();
	}
}
