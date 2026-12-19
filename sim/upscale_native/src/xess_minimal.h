#pragma once
// What a caller of Intel's libxess.dll needs of xess.h and xess_d3d12.h (XeSS SDK 3.0),
// written down anew. Those headers: Copyright (c) 2026 Intel Corporation, SPDX: MIT
// (inc/MIT.txt of the SDK; the licence's text is the same as in ffx_minimal.h). The DLL
// itself is under the Intel Simplified Software License and is not here.
#include <cstddef>
#include <cstdint>

namespace xess_min {

#pragma pack(push, 8)
struct Version { uint16_t major, minor, patch, reserved; };
struct Size { uint32_t x, y; };
struct InitParams {
	Size output;
	int32_t quality;
	uint32_t flags, creation_mask, visible_mask;
	void* buffer_heap;
	uint64_t buffer_offset;
	void* texture_heap;
	uint64_t texture_offset;
	void* pipelines;
};
struct ExecuteParams {
	void *color, *velocity, *depth, *exposure, *responsive, *output;
	float jitter_x, jitter_y, exposure_scale;
	uint32_t reset, width, height;
	Size color_base, velocity_base, depth_base, responsive_base, reserved, output_base;
	void* heap;
	uint32_t heap_offset;
};
#pragma pack(pop)
static_assert(sizeof(void*) != 8 || (sizeof(Version) == 8 && sizeof(InitParams) == 64 && offsetof(ExecuteParams, jitter_x) == 48 && offsetof(ExecuteParams, heap) == 120 && sizeof(ExecuteParams) == 136), "as the DLL was built");

enum : int32_t { Success = 0, UltraPerformance = 100, Performance = 101, Balanced = 102, Quality = 103, UltraQuality = 104, UltraQualityPlus = 105, Antialiasing = 106 };
enum : uint32_t { InvertedDepth = 2, ResponsiveMask = 8, LdrInput = 64, AutoExposure = 256 };

using Handle = void*;
using CreateFn = int32_t (*)(void* device, Handle*);
using InitFn = int32_t (*)(Handle, const InitParams*);
using ExecuteFn = int32_t (*)(Handle, void* list, const ExecuteParams*);
using DestroyFn = int32_t (*)(Handle);
using ScaleFn = int32_t (*)(Handle, float, float);
using VersionFn = int32_t (*)(Version*);

}  // namespace xess_min
