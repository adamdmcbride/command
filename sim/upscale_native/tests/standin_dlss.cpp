// Stands in for commandupscale_dlss.dll (dlss_abi.h) in test_upscale.cpp: keeps what it
// was given.
#include <cstdio>

#include "../src/dlss_abi.h"

#ifdef _WIN32
#define OUT extern "C" __declspec(dllexport)
#else
#define OUT extern "C" __attribute__((visibility("default")))
#endif

OUT command_upscale_dlss_setup standin_dlss_setup{};
OUT command_upscale_dlss_frame standin_dlss_frame{};
OUT void* standin_dlss_list = nullptr;
OUT int standin_dlss_living = 0;

OUT int32_t command_upscale_dlss_open(const wchar_t*, const command_upscale_dlss_setup* setup, void** self, char* why, uint32_t why_size) {
	*self = nullptr;
	if (setup->device == nullptr) {
		std::snprintf(why, why_size, "%s", "NGX does not start on this graphics card or driver");
		return 1;
	}
	standin_dlss_setup = *setup;
	standin_dlss_living++;
	*self = &standin_dlss_living;
	return 0;
}

OUT int32_t command_upscale_dlss_record(void*, void* list, const command_upscale_dlss_frame* frame, char* why, uint32_t why_size) {
	standin_dlss_frame = *frame;
	standin_dlss_list = list;
	if (frame->reactive == nullptr) {
		std::snprintf(why, why_size, "%s", "no mask");
		return 1;
	}
	return 0;
}

OUT void command_upscale_dlss_close(void*) { standin_dlss_living--; }
