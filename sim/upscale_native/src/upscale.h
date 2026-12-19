#pragma once
// A vendor's upscaler and the list its commands are written to. No Godot, and no vendor's
// SDK: their files are loaded when the program runs (DLSS through an adapter of ours that
// the owner builds with NVIDIA's SDK, dlss_adapter.cpp, also loaded when it runs).
#include <cstdint>
#include <memory>
#include <string>

namespace upscale {

struct Setup {
	std::string driver;        // "d3d12", "vulkan", or "none" (tests)
	std::string provider;      // FSR: which version of those in the DLL ("3.", "4.")
	void* device = nullptr;
	void* queue = nullptr;
	// (Vulkan only: its physical device, instance, queue family, and how its commands are found)
	void* physical = nullptr;
	void* instance = nullptr;
	void* device_proc = nullptr;
	uint32_t family = 0;
	uint32_t render_width = 0, render_height = 0, width = 0, height = 0;
	uint32_t frames = 2;
	bool hdr = true;
};

struct Frame {
	// native resources: the four read ones last read by compute, the output last written
	void *color = nullptr, *depth = nullptr, *motion = nullptr, *reactive = nullptr, *output = nullptr;
	uint32_t render_width = 0, render_height = 0, width = 0, height = 0;
	// where in its pixel the small picture was drawn from (right and down are more)
	float jitter_x = 0, jitter_y = 0;
	bool reset = false;
	float delta_ms = 16.6f, near_plane = 1.0f, far_plane = 1000.0f, fov = 1.0f, sharpness = 0.0f;
};

// Every function returns what is wrong, "" for nothing.
class Vendor {
public:
	virtual ~Vendor() = default;
	virtual std::string open(const std::string& folder, const Setup& setup) = 0;
	virtual std::string record(void* list, const Frame& frame) = 0;
	virtual std::string version() const { return {}; }
};

// A command list on the engine's queue. The engine was made to hand over what it had
// recorded before, so this one runs after it and before what comes next.
class Backend {
public:
	virtual ~Backend() = default;
	virtual std::string open(const Setup& setup) = 0;
	virtual std::string begin(void** list) = 0;
	virtual std::string submit() = 0;
	virtual void wait() = 0;
};

class Library {
public:
	~Library();
	bool open(const std::string& path);
	void* symbol(const char* name) const;
	explicit operator bool() const { return handle_ != nullptr; }

private:
	void* handle_ = nullptr;
};

std::unique_ptr<Vendor> make_vendor(const std::string& kind);   // null: not in this build
// How the commands of that Vulkan device are found (null: no Vulkan here).
void* vulkan_device_proc(void* instance);
std::unique_ptr<Backend> make_backend(const std::string& driver);
// The file a vendor's entry points are in.
std::string file_of(const std::string& kind, const std::string& driver = "d3d12");
std::string join(const std::string& folder, const std::string& file);

}  // namespace upscale
