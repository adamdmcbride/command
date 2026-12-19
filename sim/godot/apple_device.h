// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Adam McBride. MIT: the terms are in LICENSE-MIT.txt beside this file.
// What Metal and the system say of an Apple device's graphics, memory and heat
// (APPLE-FIX). Knows no game and no Godot; nothing here is read by the simulation.
// On other systems every read is empty (present false, numbers -1 or 0).
//
//   Read()         Metal: the GPU family (AppleN), Metal 3/4, the working set Metal
//                  grants, the longest buffer, MetalFX's four scalers; macOS: the
//                  graphics core count (IOKit); the screen's most pictures a second;
//                  and ReadProcess(). From the main thread (it asks the screen).
//   ReadProcess()  heat (ProcessInfo.thermalState), Low Power Mode and, on iOS, the
//                  app's memory limit (os_proc_available_memory and what it holds).
//                  Any thread.
#pragma once

#include <cstdint>
#include <string>

namespace apple {

struct Process {
	int thermal = -1;              // 0 nominal, 1 fair, 2 serious, 3 critical
	int lowPower = -1;             // the player asked the system to save power
	int64_t appLimitMb = -1;       // iOS: what this app may hold before the system ends it
	int64_t appAvailableMb = -1;   // iOS: of that, what it may still take
};

struct Device {
	bool present = false;          // a Metal device was found
	std::string name;              // "Apple M3 Max", "Apple A18 Pro GPU"
	int family = 0;                // the highest AppleN it supports (0: none known)
	bool metal3 = false, metal4 = false;
	int64_t workingSetMb = -1;     // recommendedMaxWorkingSetSize
	int64_t maxBufferMb = -1;      // maxBufferLength
	int gpuCores = 0;              // macOS: IOKit's gpu-core-count (0: not said)
	bool fxSpatial = false, fxTemporal = false, fxInterpolator = false, fxDenoised = false;
	int maxFps = 0;                // the main screen's most (ProMotion: 120)
	Process process;
};

Device Read();
Process ReadProcess();

}  // namespace apple
