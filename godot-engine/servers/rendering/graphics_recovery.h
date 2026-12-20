/**************************************************************************/
/*  graphics_recovery.h                                                   */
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

#pragma once

#include "core/string/ustring.h"

// A graphics card that fails does not close the game (project setting application/run/graphics_recovery, off by
// default): the start or the loss is written to user://graphics_recovery.cfg and the game starts itself again one
// step simpler, at most three times: without ray tracing, then the Mobile renderer, then Compatibility. It goes
// back to the normal way once the game, the engine, the card or its driver is another one. What counts as failing:
// the device lost, no swap chain for the window, a start that hangs, and (found by the next start) a start that
// ended before thirty frames were drawn: the first time one ends so where this step has worked before it is only
// tried again, as it may have been something else.
// After Mozilla's DriverCrashGuard (a mark before the driver is used, taken away after; another driver or version is
// another chance) and Chromium's GPU process fallback stack.
//
// For scripts: the environment variables GODOT_GRAPHICS_STEP ("0" to "3") and GODOT_GRAPHICS_RECOVERED ("" or why
// this start is a simpler one: "lost", "window", "hang" or "start"; empty from the second simpler start on).
// GODOT_GRAPHICS_RECOVERY=off turns it off for a process. Tests: GODOT_GRAPHICS_FAULT=<lost|window|hang|crash>[:frame
// [:below step]] makes one fail, GODOT_GRAPHICS_NO_ALERT=1 leaves out the last message.
class GraphicsRecovery {
public:
	enum Step {
		STEP_NORMAL,
		STEP_NO_RAYS,
		STEP_MOBILE,
		STEP_COMPATIBILITY,
		STEP_MAX,
	};

	static void remember_command_line(int p_argc, char *p_argv[]);
	// Before the driver is chosen; the method is empty unless it was asked for on the command line.
	static void begin(String &r_rendering_method, const String &p_rendering_driver, bool p_enabled);
	static bool are_rays_allowed();
	static void set_device_has_rays(bool p_has_rays);
	static void alive(); // Each turn of the main loop, drawn or not.
	static void frame_drawn();
	static void swap_chain_prepared(bool p_ok);
	static bool is_window_fault_wanted();
	// Does not come back where the game starts again; returns where recovery is off.
	static void device_lost(const char *p_why);
	static void end();

	// A renderer or driver saved in the game's own file of settings (application/config/project_settings_override)
	// that this engine does not have or that does not start: taken out of that file, so it is tried once only.
	// GODOT_GRAPHICS_FORGOT tells scripts what it was.
	static bool forget_saved_choice();
	static bool is_saved_choice_dropped();
	static String get_usual_driver(); // For Forward+ and Mobile, on this system.
};
