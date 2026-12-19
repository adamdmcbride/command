// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Adam McBride. MIT: the terms are in LICENSE-MIT.txt beside this file.

#include "apple_device_source.h"

#include <godot_cpp/core/class_db.hpp>

#include "apple_device.h"

using namespace godot;

namespace {

void PutProcess(const apple::Process& p, Dictionary* d) {
	(*d)["thermal"] = p.thermal;
	(*d)["low_power"] = p.lowPower;
	(*d)["app_limit_mb"] = p.appLimitMb;
	(*d)["app_available_mb"] = p.appAvailableMb;
}

}  // namespace

Dictionary AppleDeviceSource::read() {
	Dictionary d;
	const apple::Device a = apple::Read();
	if (!a.present) return d;
	d["name"] = String::utf8(a.name.c_str());
	d["family"] = a.family;
	d["metal3"] = a.metal3;
	d["metal4"] = a.metal4;
	d["working_set_mb"] = a.workingSetMb;
	d["max_buffer_mb"] = a.maxBufferMb;
	d["gpu_cores"] = a.gpuCores;
	Dictionary fx;
	fx["spatial"] = a.fxSpatial;
	fx["temporal"] = a.fxTemporal;
	fx["interpolator"] = a.fxInterpolator;
	fx["denoised"] = a.fxDenoised;
	d["metalfx"] = fx;
	d["max_fps"] = a.maxFps;
	PutProcess(a.process, &d);
	return d;
}

Dictionary AppleDeviceSource::process() {
	Dictionary d;
	PutProcess(apple::ReadProcess(), &d);
	return d;
}

void AppleDeviceSource::_bind_methods() {
	ClassDB::bind_method(D_METHOD("read"), &AppleDeviceSource::read);
	ClassDB::bind_method(D_METHOD("process"), &AppleDeviceSource::process);
}
