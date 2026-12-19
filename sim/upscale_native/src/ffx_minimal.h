#pragma once
// The few declarations of AMD's FidelityFX API (ffx_api.h, ffx_api_types.h,
// ffx_upscale.h, ffx_api_dx12.h of SDK 2.4) that a caller of its DLL needs, written down
// anew. Those headers are in the MIT part of the SDK's licence:
// Copyright (C) 2026 Advanced Micro Devices, Inc. Permission is hereby granted, free of
// charge, to any person obtaining a copy of this software and associated documentation
// files (the "Software"), to deal in the Software without restriction, including without
// limitation the rights to use, copy, modify, merge, publish, distribute, sublicense,
// and/or sell copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions: The above copyright notice and
// this permission notice shall be included in all copies or substantial portions of the
// Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
// PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
// HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
// CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR
// THE USE OR OTHER DEALINGS IN THE SOFTWARE.
#include <cstddef>
#include <cstdint>

#include "vulkan_minimal.h"

namespace ffx_min {

struct Header { uint64_t type; Header* next; };
using Context = void*;
using Message = void (*)(uint32_t, const wchar_t*);
struct Size { uint32_t width, height; };
struct Coords { float x, y; };
struct ResourceDescription { uint32_t type, format, width, height, depth, mips, flags, usage; };
struct Resource { void* resource; ResourceDescription description; uint32_t state; };
struct Alloc { void* user; void* (*alloc)(void*, uint64_t); void (*dealloc)(void*, void*); };

enum : uint32_t { Ok = 0 };
enum : uint64_t { CreateUpscale = 0x00010000, DispatchUpscale = 0x00010001, BackendDx12 = 0x2, BackendVulkan = 0x01000003, QueryVersions = 4, OverrideVersion = 5, QueryProvider = 6 };
enum : uint32_t { Hdr = 1, DepthInverted = 8, AutoExposure = 32 };
enum : uint32_t { Rgba16f = 4, Rg16f = 18, R8 = 25, R32f = 28 };
enum : uint32_t { Texture2d = 2, UsageRead = 0, UsageUav = 2, StateUav = 2, StateComputeRead = 4 };

struct CreateUpscaleDesc { Header header; uint32_t flags; Size max_render; Size max_upscale; Message message; };
struct CreateDx12Desc { Header header; void* device; };
struct CreateVulkanDesc { Header header; vk_min::Device device; };
struct Versions { Header header; uint64_t create_type; void* device; uint64_t* count; uint64_t* ids; const char** names; };
struct Override { Header header; uint64_t id; };
struct Provider { Header header; uint64_t id; const char* name; };
struct Dispatch {
	Header header;
	void* command_list;
	Resource color, depth, motion, exposure, reactive, transparency, output;
	Coords jitter, motion_scale;
	Size render, upscale;
	bool sharpen;
	float sharpness, frame_ms, pre_exposure;
	bool reset;
	float near_plane, far_plane, fov, view_to_metres;
	uint32_t flags;
};
static_assert(sizeof(void*) != 8 || (sizeof(Header) == 16 && sizeof(ResourceDescription) == 32 && sizeof(Resource) == 48 && sizeof(CreateUpscaleDesc) == 48 && offsetof(CreateUpscaleDesc, message) == 40), "as the DLL was built");
static_assert(sizeof(void*) != 8 || (offsetof(Dispatch, color) == 24 && offsetof(Dispatch, output) == 24 + 6 * 48 && offsetof(Dispatch, jitter) == 24 + 7 * 48 && offsetof(Dispatch, sharpen) == 24 + 7 * 48 + 32 && offsetof(Dispatch, reset) == 24 + 7 * 48 + 48 && sizeof(Dispatch) == 24 + 7 * 48 + 72), "as the DLL was built");

using CreateFn = uint32_t (*)(Context*, Header*, const Alloc*);
using DestroyFn = uint32_t (*)(Context*, const Alloc*);
using QueryFn = uint32_t (*)(Context*, Header*);
using DispatchFn = uint32_t (*)(Context*, const Header*);

}  // namespace ffx_min
