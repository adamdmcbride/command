// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Adam McBride. MIT: the terms are in LICENSE-MIT.txt beside this file.
// apple_device.h for GDScript (foundation/apple_hw_v1.gd asks it).
#pragma once

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/dictionary.hpp>

class AppleDeviceSource : public godot::RefCounted {
	GDCLASS(AppleDeviceSource, godot::RefCounted)

public:
	// Metal's facts of this device; {} where there is no Metal device (another
	// system). From the main thread.
	godot::Dictionary read();
	// Heat, Low Power Mode and the app's memory limit: {"thermal", "low_power",
	// "app_limit_mb", "app_available_mb"} (-1: not said). Any thread.
	godot::Dictionary process();

protected:
	static void _bind_methods();
};
