#include "upscale.h"

#include <cstring>
#include <vector>

#include "dlss_abi.h"
#include "ffx_minimal.h"
#include "xess_minimal.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace upscale {

bool Library::open(const std::string& path) {
#ifdef _WIN32
	std::wstring wide(size_t(MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0)), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wide.data(), int(wide.size()));
	for (wchar_t& c : wide) {
		c = c == L'/' ? L'\\' : c;
	}
	// (only that folder and the system's: not whatever lies in the current one)
	handle_ = LoadLibraryExW(wide.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
#else
	handle_ = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
	return handle_ != nullptr;
}

Library::~Library() {
	if (handle_ != nullptr) {
#ifdef _WIN32
		FreeLibrary(HMODULE(handle_));
#else
		dlclose(handle_);
#endif
	}
}

void* Library::symbol(const char* name) const {
#ifdef _WIN32
	return handle_ != nullptr ? reinterpret_cast<void*>(GetProcAddress(HMODULE(handle_), name)) : nullptr;
#else
	return handle_ != nullptr ? dlsym(handle_, name) : nullptr;
#endif
}

std::string join(const std::string& folder, const std::string& file) {
	return folder.empty() || folder.back() == '/' || folder.back() == '\\' ? folder + file : folder + "/" + file;
}

namespace {

template <class F>
bool take(const Library& library, const char* name, F& into) {
	into = reinterpret_cast<F>(library.symbol(name));
	return into != nullptr;
}

class Fsr final : public Vendor {
public:
	~Fsr() override {
		if (context_ != nullptr) {
			destroy_(&context_, nullptr);
		}
	}

	std::string open(const std::string& folder, const Setup& setup) override {
		if (!library_.open(join(folder, file_of("fsr4", setup.driver)))) {
			return "its file cannot be loaded";
		}
		if (!take(library_, "ffxCreateContext", create_) || !take(library_, "ffxDestroyContext", destroy_) || !take(library_, "ffxQuery", query_) || !take(library_, "ffxDispatch", dispatch_)) {
			return "its file lacks an entry point";
		}
		// which of the versions in it
		const bool vulkan = setup.driver == "vulkan";
		vulkan_ = {setup.device, setup.physical, reinterpret_cast<vk_min::DeviceProc>(setup.device_proc)};
		uint64_t count = 0;
		ffx_min::Versions versions{{ffx_min::QueryVersions, nullptr}, ffx_min::CreateUpscale, vulkan ? static_cast<void*>(&vulkan_) : setup.device, &count, nullptr, nullptr};
		if (query_(nullptr, &versions.header) != ffx_min::Ok || count == 0) {
			return "it offers nothing on this graphics card";
		}
		std::vector<uint64_t> ids(count);
		std::vector<const char*> names(count, nullptr);
		versions.ids = ids.data();
		versions.names = names.data();
		if (query_(nullptr, &versions.header) != ffx_min::Ok) {
			return "it does not say what it offers";
		}
		size_t at = size_t(count);
		for (size_t index = 0; index < size_t(count) && at == size_t(count); index++) {
			if (names[index] != nullptr && std::strncmp(names[index], setup.provider.c_str(), setup.provider.size()) == 0) {
				at = index;
			}
		}
		if (at == size_t(count)) {
			return "this graphics card or driver does not have that version";
		}
		version_ = names[at];
		ffx_min::Override wanted{{ffx_min::OverrideVersion, nullptr}, ids[at]};
		ffx_min::CreateDx12Desc backend{{ffx_min::BackendDx12, &wanted.header}, setup.device};
		ffx_min::CreateVulkanDesc vulkan_backend{{ffx_min::BackendVulkan, &wanted.header}, vulkan_};
		ffx_min::CreateUpscaleDesc desc{{ffx_min::CreateUpscale, vulkan ? &vulkan_backend.header : &backend.header}, (setup.hdr ? ffx_min::Hdr : 0u) | ffx_min::DepthInverted | ffx_min::AutoExposure, {setup.render_width, setup.render_height}, {setup.width, setup.height}, nullptr};
		if (create_(&context_, &desc.header, nullptr) != ffx_min::Ok) {
			context_ = nullptr;
			return "it could not be started";
		}
		return {};
	}

	std::string record(void* list, const Frame& f) override {
		using namespace ffx_min;
		const auto small = [&](void* resource, uint32_t format) { return Resource{resource, {Texture2d, format, f.render_width, f.render_height, 1, 1, 0, UsageRead}, StateComputeRead}; };
		Dispatch d{};
		d.header.type = DispatchUpscale;
		d.command_list = list;
		d.color = small(f.color, Rgba16f);
		d.depth = small(f.depth, R32f);
		d.motion = small(f.motion, Rg16f);
		d.reactive = small(f.reactive, R8);
		d.output = Resource{f.output, {Texture2d, Rgba16f, f.width, f.height, 1, 1, 0, UsageUav}, StateUav};
		// (theirs is how far the picture was moved, ours where it was drawn from)
		d.jitter = {-f.jitter_x, -f.jitter_y};
		d.motion_scale = {float(f.render_width), float(f.render_height)};
		d.render = {f.render_width, f.render_height};
		d.upscale = {f.width, f.height};
		d.sharpen = f.sharpness > 0.0f;
		d.sharpness = f.sharpness;
		d.frame_ms = f.delta_ms;
		d.pre_exposure = 1.0f;
		d.reset = f.reset;
		d.near_plane = f.near_plane;
		d.far_plane = f.far_plane;
		d.fov = f.fov;
		d.view_to_metres = 1.0f;
		return dispatch_(&context_, &d.header) == Ok ? std::string() : std::string("it failed");
	}

	std::string version() const override { return version_; }

private:
	Library library_;
	vk_min::Device vulkan_;
	ffx_min::Context context_ = nullptr;
	ffx_min::CreateFn create_ = nullptr;
	ffx_min::DestroyFn destroy_ = nullptr;
	ffx_min::QueryFn query_ = nullptr;
	ffx_min::DispatchFn dispatch_ = nullptr;
	std::string version_;
};

class Xess final : public Vendor {
public:
	~Xess() override {
		if (handle_ != nullptr) {
			destroy_(handle_);
		}
	}

	std::string open(const std::string& folder, const Setup& setup) override {
		xess_min::CreateFn create = nullptr;
		xess_min::InitFn init = nullptr;
		xess_min::ScaleFn velocity = nullptr;
		xess_min::VersionFn version = nullptr;
		if (!library_.open(join(folder, file_of("xess", setup.driver)))) {
			return "its file cannot be loaded";
		}
		if (!take(library_, "xessD3D12CreateContext", create) || !take(library_, "xessD3D12Init", init) || !take(library_, "xessD3D12Execute", execute_) || !take(library_, "xessDestroyContext", destroy_) || !take(library_, "xessSetVelocityScale", velocity) || !take(library_, "xessGetVersion", version)) {
			return "its file lacks an entry point";
		}
		xess_min::Version v{};
		if (version(&v) == xess_min::Success) {
			version_ = std::to_string(v.major) + "." + std::to_string(v.minor) + "." + std::to_string(v.patch);
		}
		if (create(setup.device, &handle_) < 0) {
			handle_ = nullptr;
			return "this graphics card or driver does not run it";
		}
		const float ratio = float(setup.width) / float(setup.render_width > 0 ? setup.render_width : 1);
		xess_min::InitParams params{};
		params.output = {setup.width, setup.height};
		params.quality = ratio < 1.1f ? xess_min::Antialiasing : ratio < 1.4f ? xess_min::UltraQualityPlus : ratio < 1.6f ? xess_min::UltraQuality : ratio < 1.85f ? xess_min::Quality : ratio < 2.15f ? xess_min::Balanced : ratio < 2.65f ? xess_min::Performance : xess_min::UltraPerformance;
		params.flags = xess_min::InvertedDepth | xess_min::ResponsiveMask | (setup.hdr ? xess_min::AutoExposure : xess_min::LdrInput);
		if (init(handle_, &params) < 0) {
			return "it could not be started";
		}
		return velocity(handle_, float(setup.render_width), float(setup.render_height)) < 0 ? "it does not take our motion" : "";
	}

	std::string record(void* list, const Frame& f) override {
		xess_min::ExecuteParams p{};
		p.color = f.color;
		p.velocity = f.motion;
		p.depth = f.depth;
		p.responsive = f.reactive;
		p.output = f.output;
		p.jitter_x = -f.jitter_x;
		p.jitter_y = -f.jitter_y;
		p.exposure_scale = 1.0f;
		p.reset = f.reset ? 1 : 0;
		p.width = f.render_width;
		p.height = f.render_height;
		return execute_(handle_, list, &p) < 0 ? "it failed" : "";
	}

	std::string version() const override { return version_; }

private:
	Library library_;
	xess_min::Handle handle_ = nullptr;
	xess_min::ExecuteFn execute_ = nullptr;
	xess_min::DestroyFn destroy_ = nullptr;
	std::string version_;
};

// DLSS and DLAA: the adapter the owner built with NVIDIA's SDK (dlss_adapter.cpp, through
// dlss_abi.h), loaded from the folder of his files.
class Dlss final : public Vendor {
public:
	explicit Dlss(bool dlaa) : dlaa_(dlaa) {}
	~Dlss() override {
		if (self_ != nullptr) {
			close_(self_);
		}
	}

	std::string open(const std::string& folder, const Setup& setup) override {
		command_upscale_dlss_open_fn open = nullptr;
		if (!library_.open(join(folder, file_of("dlss", setup.driver)))) {
			return "its file cannot be loaded";
		}
		if (!take(library_, "command_upscale_dlss_open", open) || !take(library_, "command_upscale_dlss_record", record_) || !take(library_, "command_upscale_dlss_close", close_)) {
			return "its file lacks an entry point";
		}
		if (dlaa_ != (setup.width == setup.render_width && setup.height == setup.render_height)) {
			return dlaa_ ? "DLAA is at full size only" : "DLSS enlarges: at full size it is DLAA";
		}
		std::wstring wide;
#ifdef _WIN32
		wide.assign(size_t(MultiByteToWideChar(CP_UTF8, 0, folder.c_str(), -1, nullptr, 0)), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, folder.c_str(), -1, wide.data(), int(wide.size()));
		if (!wide.empty()) {
			wide.pop_back();
		}
#else
		// (only the tests' stand-in is loaded here; it does not read the name)
		wide.assign(folder.begin(), folder.end());
#endif
		const command_upscale_dlss_setup s{COMMAND_UPSCALE_DLSS_ABI, setup.device, setup.render_width, setup.render_height, setup.width, setup.height, setup.hdr ? 1 : 0, dlaa_ ? 1 : 0};
		char why[256] = {};
		if (open(wide.c_str(), &s, &self_, why, sizeof why) != 0) {
			self_ = nullptr;
			return why[0] != 0 ? why : "it could not be started";
		}
		return {};
	}

	std::string record(void* list, const Frame& f) override {
		if (f.color == nullptr || f.depth == nullptr || f.motion == nullptr || f.output == nullptr) {
			return "the engine gives no pictures";
		}
		const command_upscale_dlss_frame frame{f.color, f.depth, f.motion, f.reactive, f.output, f.render_width, f.render_height, f.jitter_x, f.jitter_y, f.reset ? 1 : 0, f.delta_ms};
		char why[256] = {};
		return record_(self_, list, &frame, why, sizeof why) == 0 ? std::string() : std::string(why[0] != 0 ? why : "it failed");
	}

private:
	bool dlaa_;
	Library library_;
	void* self_ = nullptr;
	command_upscale_dlss_record_fn record_ = nullptr;
	command_upscale_dlss_close_fn close_ = nullptr;
};

// For tests: nothing is written to it.
class NoBackend final : public Backend {
public:
	std::string open(const Setup&) override { return {}; }
	std::string begin(void** list) override {
		*list = this;
		return {};
	}
	std::string submit() override { return {}; }
	void wait() override {}
};

}  // namespace

std::string file_of(const std::string& kind, const std::string& driver) {
	// (on another system than Windows only the test's stand-in exists)
#if defined(_WIN32)
	const bool windows = true;
#else
	const bool windows = false;
#endif
	if (kind == "fsr3" || kind == "fsr4") {
		return windows ? (driver == "vulkan" ? "amd_fidelityfx_loader_vk.dll" : "amd_fidelityfx_loader_dx12.dll") : "libstandin_upscaler.so";
	}
	if (kind == "xess") {
		return windows ? "libxess.dll" : "libstandin_upscaler.so";
	}
	// (the adapter; NVIDIA's nvngx_dlss.dll lies beside it and NGX finds it there)
	if (kind == "dlss" || kind == "dlaa") {
		return windows ? "commandupscale_dlss.dll" : "libstandin_dlss.so";
	}
	return "";
}

std::unique_ptr<Vendor> make_vendor(const std::string& kind) {
	if (kind == "fsr3" || kind == "fsr4") {
		return std::make_unique<Fsr>();
	}
	if (kind == "xess") {
		return std::make_unique<Xess>();
	}
	return kind == "dlss" || kind == "dlaa" ? std::make_unique<Dlss>(kind == "dlaa") : nullptr;
}

#ifndef _WIN32
std::unique_ptr<Backend> make_d3d12() { return nullptr; }
#else
std::unique_ptr<Backend> make_d3d12();
#endif

std::unique_ptr<Backend> make_vulkan();

void* vulkan_device_proc(void* instance) {
#ifdef _WIN32
	const HMODULE loader = GetModuleHandleW(L"vulkan-1.dll");
	const auto proc = loader != nullptr ? reinterpret_cast<vk_min::InstanceProc>(GetProcAddress(loader, "vkGetInstanceProcAddr")) : nullptr;
	return proc != nullptr ? reinterpret_cast<void*>(proc(instance, "vkGetDeviceProcAddr")) : nullptr;
#else
	(void)instance;
	return nullptr;
#endif
}

std::unique_ptr<Backend> make_backend(const std::string& driver) {
	if (driver == "none") {
		return std::make_unique<NoBackend>();
	}
	if (driver == "vulkan") {
		return make_vulkan();
	}
	return driver == "d3d12" ? make_d3d12() : nullptr;
}

}  // namespace upscale
