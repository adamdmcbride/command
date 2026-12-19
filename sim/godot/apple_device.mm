// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Adam McBride. MIT: the terms are in LICENSE-MIT.txt beside this file.
// See apple_device.h. Objective-C++, built on Apple systems only (apple_device.cpp
// elsewhere). Classes and selectors newer than the oldest system we run on are
// looked up by name, so one library runs from macOS 13 / iOS 16 to 27 and reads
// what each has.
#include "apple_device.h"

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <TargetConditionals.h>
#include <dlfcn.h>
#include <mach/mach.h>
#include <objc/message.h>

#if TARGET_OS_OSX
#import <AppKit/AppKit.h>
#include <IOKit/IOKitLib.h>
#else
#import <UIKit/UIKit.h>
#include <os/proc.h>
#endif

namespace apple {

namespace {

// Whether a MetalFX descriptor class of that name says it works on this device.
// MetalFX is opened, not linked: the iOS Simulator's SDK has none, and a system
// without it then has no such class.
bool Supports(const char* className, id<MTLDevice> device) {
	static void* const metalfx = dlopen("/System/Library/Frameworks/MetalFX.framework/MetalFX", RTLD_LAZY | RTLD_LOCAL);
	(void)metalfx;
	Class kind = NSClassFromString([NSString stringWithUTF8String:className]);
	SEL ask = NSSelectorFromString(@"supportsDevice:");
	if (kind == nil || ![kind respondsToSelector:ask]) return false;
	return ((BOOL (*)(id, SEL, id))objc_msgSend)(kind, ask, device);
}

#if TARGET_OS_OSX
// The graphics core count Apple's GPU driver publishes (AGXAccelerator's
// "gpu-core-count"); 0 where it does not.
int CoreCount() {
	int cores = 0;
	io_iterator_t found = 0;
	if (IOServiceGetMatchingServices(0, IOServiceMatching("AGXAccelerator"), &found) != KERN_SUCCESS) return 0;
	for (io_object_t service = IOIteratorNext(found); service != 0; service = IOIteratorNext(found)) {
		if (cores == 0) {
			CFTypeRef value = IORegistryEntryCreateCFProperty(service, CFSTR("gpu-core-count"), kCFAllocatorDefault, 0);
			if (value != nullptr) {
				if (CFGetTypeID(value) == CFNumberGetTypeID()) CFNumberGetValue((CFNumberRef)value, kCFNumberIntType, &cores);
				CFRelease(value);
			}
		}
		IOObjectRelease(service);
	}
	IOObjectRelease(found);
	return cores;
}
#endif

int MaxFps() {
#if TARGET_OS_OSX
	NSScreen* screen = [NSScreen mainScreen];
	if (screen != nil && [screen respondsToSelector:@selector(maximumFramesPerSecond)]) return int(screen.maximumFramesPerSecond);
	return 0;
#else
	return int([UIScreen mainScreen].maximumFramesPerSecond);
#endif
}

}  // namespace

Process ReadProcess() {
	Process p;
	@autoreleasepool {
		NSProcessInfo* info = [NSProcessInfo processInfo];
		if ([info respondsToSelector:@selector(thermalState)]) p.thermal = int(info.thermalState);
		if ([info respondsToSelector:@selector(isLowPowerModeEnabled)]) p.lowPower = info.isLowPowerModeEnabled ? 1 : 0;
	}
#if !TARGET_OS_OSX
	// what may still be taken, and what is held: together the limit
	const uint64_t available = os_proc_available_memory();
	task_vm_info_data_t vm;
	mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
	if (available > 0 && task_info(mach_task_self(), TASK_VM_INFO, task_info_t(&vm), &count) == KERN_SUCCESS) {
		p.appAvailableMb = int64_t(available >> 20);
		p.appLimitMb = int64_t((available + vm.phys_footprint) >> 20);
	}
#endif
	return p;
}

Device Read() {
	Device d;
	d.process = ReadProcess();
	@autoreleasepool {
		id<MTLDevice> device = MTLCreateSystemDefaultDevice();
		if (device == nil) return d;
		d.present = true;
		d.name = device.name.UTF8String ? device.name.UTF8String : "";
		// MTLGPUFamilyAppleN is 1000 + N: a system that does not know a family says no
		for (int n = 15; n >= 1; --n) {
			if ([device supportsFamily:(MTLGPUFamily)(1000 + n)]) {
				d.family = n;
				break;
			}
		}
		d.metal3 = [device supportsFamily:(MTLGPUFamily)5001];   // MTLGPUFamilyMetal3
		d.metal4 = [device supportsFamily:(MTLGPUFamily)5002];   // MTLGPUFamilyMetal4 (26+)
		if ([device respondsToSelector:@selector(recommendedMaxWorkingSetSize)]) d.workingSetMb = int64_t(device.recommendedMaxWorkingSetSize >> 20);
		d.maxBufferMb = int64_t(device.maxBufferLength >> 20);
		d.fxSpatial = Supports("MTLFXSpatialScalerDescriptor", device);
		d.fxTemporal = Supports("MTLFXTemporalScalerDescriptor", device);
		d.fxInterpolator = Supports("MTLFXFrameInterpolatorDescriptor", device);
		d.fxDenoised = Supports("MTLFXTemporalDenoisedScalerDescriptor", device);
#if TARGET_OS_OSX
		d.gpuCores = CoreCount();
#endif
		d.maxFps = MaxFps();
	}
	return d;
}

}  // namespace apple
