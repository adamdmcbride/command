#pragma once
// The few declarations of Vulkan that vulkan_backend.cpp and AMD's Vulkan files need, written
// down anew from the Vulkan specification (64-bit only): no Vulkan SDK to build with.
#include <cstdint>

#ifdef _WIN32
#define VKM_CALL __stdcall
#else
#define VKM_CALL
#endif

namespace vk_min {

using Handle = uint64_t;   // of any kind
using Proc = void (VKM_CALL*)();
using InstanceProc = Proc (VKM_CALL*)(void* instance, const char* name);
using DeviceProc = Proc (VKM_CALL*)(void* device, const char* name);

// (what AMD's Vulkan file is given as "the device")
struct Device {
	void* device = nullptr;
	void* physical = nullptr;
	DeviceProc proc = nullptr;
};

enum : uint32_t { SubmitInfoType = 4, FenceInfoType = 8, PoolInfoType = 39, AllocateInfoType = 40, BeginInfoType = 42, MemoryBarrierType = 46 };
enum : uint32_t { ResetEach = 2, OneTime = 1, SignaledFence = 1, AllCommands = 0x10000, MemoryRead = 0x8000, MemoryWrite = 0x10000 };
enum : int32_t { Success = 0, DeviceLost = -4 };

struct PoolInfo { uint32_t type; const void* next; uint32_t flags, family; };
struct AllocateInfo { uint32_t type; const void* next; Handle pool; uint32_t level, count; };
struct BeginInfo { uint32_t type; const void* next; uint32_t flags; const void* inherited; };
struct FenceInfo { uint32_t type; const void* next; uint32_t flags; };
struct MemoryBarrier { uint32_t type; const void* next; uint32_t from, to; };
struct SubmitInfo {
	uint32_t type; const void* next;
	uint32_t waits; const Handle* wait; const uint32_t* wait_stages;
	uint32_t lists; void* const* list;
	uint32_t signals; const Handle* signal;
};

}  // namespace vk_min
