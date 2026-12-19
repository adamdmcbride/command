// The vendors' calls against a stand-in library (no GPU): loading, which version, what is
// handed over, failure, letting go.
#include <cstdio>
#include <string>

#include "../src/dlss_abi.h"
#include "../src/ffx_minimal.h"
#include "../src/upscale.h"
#include "../src/xess_minimal.h"

static int checks = 0, failures = 0;
static void expect(bool ok, const std::string& what) {
	checks++;
	if (!ok) {
		failures++;
		std::printf("FAIL %s\n", what.c_str());
	}
}

int main(int argc, char** argv) {
	const std::string folder = argc > 1 ? argv[1] : ".";
	upscale::Library library;
	expect(library.open(upscale::join(folder, upscale::file_of("fsr4"))), "the stand-in is there");
	int device = 0, queue = 0, textures[5] = {};
	upscale::Setup setup;
	setup.driver = "none";
	setup.device = &device;
	setup.queue = &queue;
	setup.render_width = 1280;
	setup.render_height = 720;
	setup.width = 1920;
	setup.height = 1080;
	upscale::Frame frame;
	frame.color = &textures[0];
	frame.depth = &textures[1];
	frame.motion = &textures[2];
	frame.reactive = &textures[3];
	frame.output = &textures[4];
	frame.render_width = 1280;
	frame.render_height = 720;
	frame.width = 1920;
	frame.height = 1080;
	frame.jitter_x = 0.25f;
	frame.jitter_y = -0.375f;
	frame.reset = true;
	frame.near_plane = 2.0f;
	frame.far_plane = 4000.0f;
	auto backend = upscale::make_backend("none");
	void* list = nullptr;
	expect(backend->open(setup).empty() && backend->begin(&list).empty() && list != nullptr, "a list");
	auto& living = *static_cast<int*>(library.symbol("standin_living"));
	for (const char* kind : {"fsr3", "fsr4"}) {
		setup.provider = kind == std::string("fsr3") ? "3." : "4.";
		auto fsr = upscale::make_vendor(kind);
		expect(fsr->open(folder, setup).empty(), std::string(kind) + " opens");
		expect(*static_cast<uint64_t*>(library.symbol("standin_version")) == (setup.provider == "3." ? 31u : 40u) && fsr->version() == (setup.provider == "3." ? "3.1.6" : "4.1.2"), "the version that was asked for");
		const auto& create = *static_cast<ffx_min::CreateUpscaleDesc*>(library.symbol("standin_create"));
		expect(create.flags == (1u | 8u | 32u) && create.max_render.width == 1280 && create.max_upscale.height == 1080, "what it is made for");
		expect(fsr->record(list, frame).empty(), "a frame");
		const auto& d = *static_cast<ffx_min::Dispatch*>(library.symbol("standin_dispatch"));
		expect(d.command_list == list && d.color.resource == &textures[0] && d.output.resource == &textures[4] && d.depth.description.format == ffx_min::R32f && d.output.state == ffx_min::StateUav && d.motion.state == ffx_min::StateComputeRead, "the pictures");
		expect(d.jitter.x == -0.25f && d.jitter.y == 0.375f && d.motion_scale.x == 1280.0f && d.reset && d.near_plane == 2.0f && d.far_plane == 4000.0f && d.pre_exposure == 1.0f && d.upscale.width == 1920, "the numbers");
		expect(living == 1, "one lives");
		upscale::Frame bad = frame;
		bad.color = nullptr;
		expect(!fsr->record(list, bad).empty(), "a failure is said");
	}
	expect(living == 0, "let go");
	setup.provider = "9.";
	expect(upscale::make_vendor("fsr4")->open(folder, setup).find("version") != std::string::npos && living == 0, "a version that is not there");
	{
		auto xess = upscale::make_vendor("xess");
		expect(xess->open(folder, setup).empty() && xess->version() == "3.0.2" && living == 1, "XeSS opens");
		const auto& init = *static_cast<xess_min::InitParams*>(library.symbol("standin_init"));
		expect(init.output.x == 1920 && init.quality == xess_min::UltraQuality && init.flags == (2u | 8u | 256u), "what it is made for");
		expect(static_cast<float*>(library.symbol("standin_scale"))[0] == 1280.0f, "motion in parts of the picture");
		expect(xess->record(list, frame).empty(), "a frame of XeSS");
		const auto& e = *static_cast<xess_min::ExecuteParams*>(library.symbol("standin_execute"));
		expect(e.velocity == &textures[2] && e.responsive == &textures[3] && e.jitter_x == -0.25f && e.width == 1280 && e.reset == 1, "its numbers");
	}
	expect(living == 0, "let go of XeSS");
	setup.device = nullptr;
	expect(!upscale::make_vendor("xess")->open(folder, setup).empty() && living == 0, "no device");
	expect(!upscale::make_vendor("fsr4")->open("/nowhere", setup).empty(), "no file");
	expect(upscale::make_vendor("other") == nullptr, "nothing else");
	{
		// DLSS through the adapter the owner builds (here its stand-in)
		upscale::Library adapter;
		expect(adapter.open(upscale::join(folder, upscale::file_of("dlss"))), "the DLSS stand-in is there");
		auto& alive = *static_cast<int*>(adapter.symbol("standin_dlss_living"));
		setup.device = &device;
		auto dlss = upscale::make_vendor("dlss");
		expect(dlss != nullptr && dlss->open(folder, setup).empty() && alive == 1, "DLSS opens through its adapter");
		const auto& given = *static_cast<command_upscale_dlss_setup*>(adapter.symbol("standin_dlss_setup"));
		expect(given.abi == COMMAND_UPSCALE_DLSS_ABI && given.device == &device && given.render_width == 1280 && given.width == 1920 && given.hdr == 1 && given.dlaa == 0, "what it is made for");
		expect(dlss->record(list, frame).empty(), "a frame of DLSS");
		const auto& f = *static_cast<command_upscale_dlss_frame*>(adapter.symbol("standin_dlss_frame"));
		expect(*static_cast<void**>(adapter.symbol("standin_dlss_list")) == list && f.motion == &textures[2] && f.reactive == &textures[3] && f.jitter_x == 0.25f && f.reset == 1 && f.render_height == 720, "its numbers");
		upscale::Frame bad = frame;
		bad.reactive = nullptr;
		expect(dlss->record(list, bad) == "no mask", "its failure is said in its words");
		expect(upscale::make_vendor("dlaa")->open(folder, setup).find("full size") != std::string::npos, "DLAA only at full size");
		upscale::Setup full = setup;
		full.render_width = full.width;
		full.render_height = full.height;
		auto dlaa = upscale::make_vendor("dlaa");
		expect(dlaa->open(folder, full).empty() && given.dlaa == 1 && alive == 2, "DLAA at full size");
		dlaa.reset();
		dlss.reset();
		expect(alive == 0, "let go of DLSS");
		upscale::Setup none = setup;
		none.device = nullptr;
		expect(upscale::make_vendor("dlss")->open(folder, none) == "NGX does not start on this graphics card or driver" && alive == 0, "no device");
		expect(!upscale::make_vendor("dlss")->open("/nowhere", setup).empty(), "no adapter");
	}
#ifndef _WIN32
	expect(upscale::make_backend("d3d12") == nullptr, "no Direct3D here");
	expect(!upscale::make_backend("vulkan")->open(upscale::Setup()).empty(), "no Vulkan device, no list");
#endif
	std::printf("UPSCALE_NATIVE_%s checks=%d failures=%d\n", failures == 0 ? "PASS" : "FAIL", checks, failures);
	return failures == 0 ? 0 : 1;
}
