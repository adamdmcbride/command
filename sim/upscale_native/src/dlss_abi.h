#pragma once
// Between commandupscale and commandupscale_dlss.dll, the DLSS adapter the owner builds
// with NVIDIA's SDK (dlss_adapter.cpp). Plain C: the adapter may be built by another
// compiler (MSVC, against NVIDIA's .lib) than the rest (llvm-mingw). Ours; no NVIDIA
// declaration is in it.
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define COMMAND_UPSCALE_DLSS_ABI 1

typedef struct command_upscale_dlss_setup {
	uint32_t abi;                       // COMMAND_UPSCALE_DLSS_ABI
	void* device;                       // ID3D12Device
	uint32_t render_width, render_height, width, height;
	int32_t hdr;
	int32_t dlaa;                       // full size: anti-aliasing only
} command_upscale_dlss_setup;

typedef struct command_upscale_dlss_frame {
	void *color, *depth, *motion, *reactive, *output;   // ID3D12Resource
	uint32_t render_width, render_height;
	float jitter_x, jitter_y;           // where in its pixel the small picture was drawn from
	int32_t reset;
	float delta_ms;
} command_upscale_dlss_frame;

// Each returns 0 when all went well, else writes what is wrong into `why` (UTF-8, ends in 0).
typedef int32_t (*command_upscale_dlss_open_fn)(const wchar_t* folder, const command_upscale_dlss_setup* setup, void** self, char* why, uint32_t why_size);
typedef int32_t (*command_upscale_dlss_record_fn)(void* self, void* list, const command_upscale_dlss_frame* frame, char* why, uint32_t why_size);
typedef void (*command_upscale_dlss_close_fn)(void* self);

#ifdef __cplusplus
}
#endif
