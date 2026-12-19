// Stands in for AMD's and Intel's files in test_upscale.cpp: exports the entry points we
// call and keeps what they were given.
#include <cstring>

#include "../src/ffx_minimal.h"
#include "../src/xess_minimal.h"

#define OUT extern "C" __attribute__((visibility("default")))

OUT ffx_min::Dispatch standin_dispatch{};
OUT ffx_min::CreateUpscaleDesc standin_create{};
OUT uint64_t standin_version = 0;
OUT int standin_living = 0;
OUT xess_min::ExecuteParams standin_execute{};
OUT xess_min::InitParams standin_init{};
OUT float standin_scale[2] = {0, 0};

OUT uint32_t ffxQuery(ffx_min::Context*, ffx_min::Header* header) {
	auto* v = reinterpret_cast<ffx_min::Versions*>(header);
	if (header->type != ffx_min::QueryVersions || v->create_type != ffx_min::CreateUpscale || v->device == nullptr) {
		return 1;
	}
	if (v->names != nullptr) {
		v->ids[0] = 40;
		v->names[0] = "4.1.2";
		v->ids[1] = 31;
		v->names[1] = "3.1.6";
	}
	*v->count = 2;
	return 0;
}

OUT uint32_t ffxCreateContext(ffx_min::Context* context, ffx_min::Header* header, const ffx_min::Alloc*) {
	bool device = false;
	standin_create = *reinterpret_cast<ffx_min::CreateUpscaleDesc*>(header);
	for (ffx_min::Header* one = header->next; one != nullptr; one = one->next) {
		device = device || (one->type == ffx_min::BackendDx12 && reinterpret_cast<ffx_min::CreateDx12Desc*>(one)->device != nullptr);
		standin_version = one->type == ffx_min::OverrideVersion ? reinterpret_cast<ffx_min::Override*>(one)->id : standin_version;
	}
	if (header->type != ffx_min::CreateUpscale || !device) {
		return 6;
	}
	standin_living++;
	*context = &standin_living;
	return 0;
}

OUT uint32_t ffxDestroyContext(ffx_min::Context*, const ffx_min::Alloc*) {
	standin_living--;
	return 0;
}

OUT uint32_t ffxDispatch(ffx_min::Context*, const ffx_min::Header* header) {
	standin_dispatch = *reinterpret_cast<const ffx_min::Dispatch*>(header);
	return standin_dispatch.color.resource == nullptr ? 6 : 0;
}

OUT int32_t xessGetVersion(xess_min::Version* v) {
	*v = {3, 0, 2, 0};
	return 0;
}
OUT int32_t xessD3D12CreateContext(void* device, xess_min::Handle* handle) {
	*handle = &standin_living;
	standin_living += device != nullptr ? 1 : 0;
	return device != nullptr ? 0 : -1;
}
OUT int32_t xessD3D12Init(xess_min::Handle, const xess_min::InitParams* params) {
	standin_init = *params;
	return 0;
}
OUT int32_t xessSetVelocityScale(xess_min::Handle, float x, float y) {
	standin_scale[0] = x;
	standin_scale[1] = y;
	return 0;
}
OUT int32_t xessD3D12Execute(xess_min::Handle, void* list, const xess_min::ExecuteParams* params) {
	standin_execute = *params;
	return list != nullptr && params->color != nullptr ? 0 : -4;
}
OUT int32_t xessDestroyContext(xess_min::Handle) {
	standin_living--;
	return 0;
}
