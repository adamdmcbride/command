// commandupscale_dlss.dll: NVIDIA DLSS Super Resolution and DLAA through NGX, behind the
// plain C entry points of dlss_abi.h. commandupscale loads it when the game runs, from
// the folder of the owner's upscaler files; it is built only where the owner has put
// NVIDIA's SDK (cmake -DCOMMANDUPSCALE_NGX_DIR=<folder>), and none of its declarations
// are copied here. Follows the DLSS Programming Guide.
// NEVER COMPILED YET: there is no SDK here (everything else of the library is compiled
// for Windows with llvm-mingw, see ups1b-STATUS).
#include "dlss_abi.h"

#if defined(COMMANDUPSCALE_NGX) && defined(_WIN32)
#include <d3d12.h>
#include <nvsdk_ngx.h>
#include <nvsdk_ngx_helpers.h>

#include <cstdio>
#include <string>

namespace upscale {

namespace {

class Dlss {
public:
	~Dlss() {
		if (feature_ != nullptr) {
			NVSDK_NGX_D3D12_ReleaseFeature(feature_);
		}
		if (parameters_ != nullptr) {
			NVSDK_NGX_D3D12_DestroyParameters(parameters_);
		}
		if (started_) {
			NVSDK_NGX_D3D12_Shutdown1(device_);
		}
	}

	std::string open(const wchar_t* folder, const command_upscale_dlss_setup& setup) {
		device_ = static_cast<ID3D12Device*>(setup.device);
		setup_ = setup;
		folder_ = folder;
		const wchar_t* paths[] = {folder_.c_str()};
		NVSDK_NGX_FeatureCommonInfo info{};
		info.PathListInfo.Path = paths;
		info.PathListInfo.Length = 1;
		// (a made-up number of our own, of no account anywhere)
		if (NVSDK_NGX_FAILED(NVSDK_NGX_D3D12_Init_with_ProjectID("5b0f6a53-7c0e-4f0e-9c57-2f5f3a1de0c1", NVSDK_NGX_ENGINE_TYPE_CUSTOM, "4.8", folder_.c_str(), device_, &info))) {
			return "NGX does not start on this graphics card or driver";
		}
		started_ = true;
		if (NVSDK_NGX_FAILED(NVSDK_NGX_D3D12_GetCapabilityParameters(&parameters_))) {
			return "the driver is too old";
		}
		int there = 0;
		parameters_->Get(NVSDK_NGX_Parameter_SuperSampling_Available, &there);
		return there != 0 ? "" : "this graphics card has no DLSS";
	}

	std::string record(void* list, const command_upscale_dlss_frame& f) {
		auto* commands = static_cast<ID3D12GraphicsCommandList*>(list);
		if (feature_ == nullptr) {
			NVSDK_NGX_DLSS_Create_Params create{};
			create.Feature.InWidth = setup_.render_width;
			create.Feature.InHeight = setup_.render_height;
			create.Feature.InTargetWidth = setup_.width;
			create.Feature.InTargetHeight = setup_.height;
			const float ratio = float(setup_.width) / float(setup_.render_width);
			create.Feature.InPerfQualityValue = setup_.dlaa != 0 || ratio < 1.1f ? NVSDK_NGX_PerfQuality_Value_DLAA : ratio < 1.6f ? NVSDK_NGX_PerfQuality_Value_MaxQuality : ratio < 1.85f ? NVSDK_NGX_PerfQuality_Value_Balanced : ratio < 2.5f ? NVSDK_NGX_PerfQuality_Value_MaxPerf : NVSDK_NGX_PerfQuality_Value_UltraPerformance;
			create.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_MVLowRes | NVSDK_NGX_DLSS_Feature_Flags_DepthInverted | NVSDK_NGX_DLSS_Feature_Flags_AutoExposure | (setup_.hdr ? NVSDK_NGX_DLSS_Feature_Flags_IsHDR : 0);
			if (NVSDK_NGX_FAILED(NGX_D3D12_CREATE_DLSS_EXT(commands, 1, 1, &feature_, parameters_, &create))) {
				feature_ = nullptr;
				return "it could not be started";
			}
		}
		NVSDK_NGX_D3D12_DLSS_Eval_Params eval{};
		eval.Feature.pInColor = static_cast<ID3D12Resource*>(f.color);
		eval.Feature.pInOutput = static_cast<ID3D12Resource*>(f.output);
		eval.Feature.InSharpness = 0.0f;
		eval.pInDepth = static_cast<ID3D12Resource*>(f.depth);
		eval.pInMotionVectors = static_cast<ID3D12Resource*>(f.motion);
		eval.pInBiasCurrentColorMask = static_cast<ID3D12Resource*>(f.reactive);
		eval.InJitterOffsetX = -f.jitter_x;
		eval.InJitterOffsetY = -f.jitter_y;
		eval.InRenderSubrectDimensions.Width = f.render_width;
		eval.InRenderSubrectDimensions.Height = f.render_height;
		eval.InReset = f.reset ? 1 : 0;
		eval.InMVScaleX = float(f.render_width);
		eval.InMVScaleY = float(f.render_height);
		eval.InFrameTimeDeltaInMsec = f.delta_ms;
		return NVSDK_NGX_FAILED(NGX_D3D12_EVALUATE_DLSS_EXT(commands, feature_, parameters_, &eval)) ? "it failed" : "";
	}

private:
	command_upscale_dlss_setup setup_{};
	std::wstring folder_;
	ID3D12Device* device_ = nullptr;
	NVSDK_NGX_Handle* feature_ = nullptr;
	NVSDK_NGX_Parameter* parameters_ = nullptr;
	bool started_ = false;
};

}  // namespace

int32_t said(const std::string& wrong, char* why, uint32_t size) {
	if (why != nullptr && size > 0) {
		std::snprintf(why, size, "%s", wrong.c_str());
	}
	return wrong.empty() ? 0 : 1;
}

}  // namespace upscale

#define DLSS_OUT extern "C" __declspec(dllexport)

DLSS_OUT int32_t command_upscale_dlss_open(const wchar_t* folder, const command_upscale_dlss_setup* setup, void** self, char* why, uint32_t why_size) {
	*self = nullptr;
	if (setup == nullptr || setup->abi != COMMAND_UPSCALE_DLSS_ABI) {
		return upscale::said("the DLSS adapter is of another version", why, why_size);
	}
	auto* dlss = new upscale::Dlss();
	const std::string wrong = dlss->open(folder, *setup);
	if (!wrong.empty()) {
		delete dlss;
		return upscale::said(wrong, why, why_size);
	}
	*self = dlss;
	return 0;
}

DLSS_OUT int32_t command_upscale_dlss_record(void* self, void* list, const command_upscale_dlss_frame* frame, char* why, uint32_t why_size) {
	return upscale::said(static_cast<upscale::Dlss*>(self)->record(list, *frame), why, why_size);
}

DLSS_OUT void command_upscale_dlss_close(void* self) { delete static_cast<upscale::Dlss*>(self); }
#endif
