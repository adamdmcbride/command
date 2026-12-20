// Link with dispatcher/src/dispatcher.cpp. Times and the sgsr1 picture score are synthetic; the
// ratio follows the Iris at 1080p output (studio/tests/upscale_half, claude/upscale-fp16): SGSR 1
// 1.65 ms against 3.20 ms for FSR 1's EASU pass.
#include "../binding/upscale_jobs.h"
#include "../binding/adaptive_graph.h"
#include "../../dispatcher/include/dispatcher.h"
#include <cassert>
#include <cstdio>
#include <string>

int main() {
	using Graph = adaptive::Graph;
	using Up = Graph::Upscale;
	Dispatcher *core = dispatcher_new();
	auto say = [core](const char *line) { return std::string(dispatcher_say(core, line)); };
	auto chosen = [&](const char *name) { return say("decide") == std::string("use upscale ") + name + "\n"; };
	auto trial = [&](const char *a, double ga, const char *b, double gb) {
		for (int i = 0; i < 3; ++i) {
			assert(say(("sample upscale " + std::string(a) + " gpu=" + std::to_string(ga)).c_str()).empty());
			assert(say(("sample upscale " + std::string(b) + " gpu=" + std::to_string(gb)).c_str()).empty());
		}
	};

	// A Godot build without Viewport::SCALING_3D_MODE_SGSR: FSR 1 stays the scaled filter.
	say("machine key=no_sgsr api=vulkan has=compute,storage_images,sampled_images_48,mesa_handoff");
	assert(say(adaptive::upscale_jobs).empty());
	assert(chosen("off"));
	assert(say("works upscale sgsr1").starts_with("no"));
	assert(say(adaptive::scaled_jobs).empty());
	assert(chosen("fsr1"));
	assert(Graph::upscale(0.67f, true, true, false, "fsr1", false) == Up::Fsr1);
	assert(Graph::upscale(0.67f, true, false, false, "", false) == Up::Fsr1);

	// The fork has the mode: SGSR 1 replaces FSR 1 for full-core scaled output, calibrated or not.
	say("machine key=sgsr api=vulkan has=compute,storage_images,sampled_images_48,mesa_handoff,studio_sgsr");
	assert(say(adaptive::upscale_jobs).empty());
	assert(chosen("off")); // the unscaled list keeps full size until a scored measurement says otherwise
	assert(say("works upscale sgsr1") == "yes\n");
	assert(say(adaptive::scaled_jobs).empty());
	assert(say(adaptive::native_sgsr_today).empty());
	assert(chosen("sgsr1"));
	assert(Graph::upscale(0.67f, true, true, false, "sgsr1", true) == Up::Sgsr1);
	assert(Graph::upscale(0.67f, true, false, false, "", true) == Up::Sgsr1);
	assert(Graph::upscale(0.5f, true, false, false, "", true) == Up::Sgsr1);
	assert(Graph::upscale(0.67f, false, true, false, "sgsr1", true) == Up::Linear); // not the full core
	assert(Graph::upscale(1.0f, true, true, false, "sgsr1", true) == Up::NativeSize);
	assert(Graph::upscale(0.67f, true, true, false, "fsr2", true) == Up::Fsr2);
	assert(Graph::upscale(0.67f, true, true, true, "metalfx_temporal", true) == Up::MetalFX);
	assert(Graph::upscale(0.67f, true, true, false, "metalfx_temporal", true) == Up::Sgsr1); // not offered

	// The combined profile now carries an SGSR 1 score. The display scaler still
	// needs a machine-specific picture before the dispatcher can take a sample.
	assert(say("sample upscale display gpu=1.65").starts_with("error:"));
	assert(say("works upscale sgsr2").starts_with("no"));
	assert(say("works upscale sgsr1_fused").starts_with("no"));
	say("picture upscale sgsr1 score=65.3");
	trial("fsr1", 3.20, "sgsr1", 1.65);
	assert(chosen("sgsr1")); // the same picture, clearly cheaper
	say("picture upscale sgsr1 score=60");
	say("machine key=sgsr_worse api=vulkan has=compute,storage_images,sampled_images_48,mesa_handoff,studio_sgsr");
	assert(say(adaptive::scaled_jobs).empty());
	assert(say(adaptive::native_sgsr_today).empty());
	trial("fsr1", 3.20, "sgsr1", 1.65);
	assert(chosen("sgsr1")); // FSR 1 looks better here, but today's appearance stays until the owner sees pictures
	say("approve upscale fsr1");
	assert(chosen("fsr1"));
	assert(Graph::upscale(0.67f, true, true, false, "fsr1", true) == Up::Fsr1);
	say("unapprove upscale fsr1");

	// SGSR 1 failed here (a crash while it was tried, or a driver refusal): back to FSR 1.
	say("machine key=sgsr_fails api=vulkan has=compute,storage_images,sampled_images_48,mesa_handoff,studio_sgsr");
	assert(say(adaptive::scaled_jobs).empty());
	assert(say(adaptive::native_sgsr_today).empty());
	assert(chosen("sgsr1"));
	say("fail upscale sgsr1 why=\"device lost\"");
	assert(chosen("fsr1"));
	assert(say("works upscale sgsr1").starts_with("no"));
	const std::string saved = say("keep");
	say("machine key=sgsr_fails api=vulkan has=compute,storage_images,sampled_images_48,mesa_handoff,studio_sgsr");
	assert(say(adaptive::scaled_jobs).empty());
	assert(say(adaptive::native_sgsr_today).empty());
	say(saved.c_str());
	assert(chosen("fsr1")); // the failure is kept for this machine

	// Lean or Compatibility: the studio does not advertise sgsr, so FSR 1's rules apply.
	say("machine key=lean api=vulkan has=lean");
	assert(say(adaptive::scaled_jobs).empty());
	assert(chosen("fsr1"));
	dispatcher_free(core);
	puts("SGSR1_POLICY_PASS");
}
