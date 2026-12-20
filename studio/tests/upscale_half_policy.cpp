// Link with dispatcher/src/dispatcher.cpp. The timings are the Pi 5 measurements of
// studio/tests/upscale_half/RESULTS.md (stock V3DV: FP16 slower; V3DV with Command-OS patch 0039: FP16 faster).
#include "../binding/upscale_jobs.h"
#include "../../dispatcher/include/dispatcher.h"
#include <cassert>
#include <cstdio>
#include <string>

int main() {
	Dispatcher *core = dispatcher_new();
	auto say = [core](const char *line) { return std::string(dispatcher_say(core, line)); };
	auto chosen = [&](const char *name) { return say("decide") == std::string("use upscale ") + name + "\n"; };
	auto trial = [&](const char *a, double ga, const char *b, double gb) {
		for (int i = 0; i < 3; ++i) {
			assert(say(("sample upscale " + std::string(a) + " gpu=" + std::to_string(ga)).c_str()).empty());
			assert(say(("sample upscale " + std::string(b) + " gpu=" + std::to_string(gb)).c_str()).empty());
		}
	};
	// Without 16-bit floats the half variant is never a candidate.
	say("machine key=no_half api=vulkan has=compute,storage_images,sampled_images_48");
	assert(say(adaptive::upscale_jobs).empty()); // its picture lines
	assert(chosen("off"));
	assert(say(adaptive::scaled_jobs).empty());
	assert(chosen("fsr1"));
	say("approve upscale fsr1_half");
	trial("fsr1", 3.0, "fsr1_half", 1.0);
	assert(chosen("fsr1")); // faster and approved, but this machine has no float16
	// Pi 5 on stock V3DV: 16-bit floats are reported but slower (EASU+RCAS 300 against 223 ms).
	say("machine key=pi5 api=vulkan has=compute,storage_images,sampled_images_48,float16");
	assert(say(adaptive::scaled_jobs).empty());
	say("approve upscale fsr1_half");
	trial("fsr1", 223.2, "fsr1_half", 306.2);
	assert(chosen("fsr1"));
	// Pi 5 with V3DV patch 0039 (two halves per register): EASU+RCAS 157 against 212 ms.
	say("machine key=pi5_half_pairs api=vulkan has=compute,storage_images,sampled_images_48,float16");
	assert(say(adaptive::scaled_jobs).empty());
	trial("fsr1", 212.4, "fsr1_half", 156.8);
	assert(chosen("fsr1_half")); // the owner's approval carries over machines
	say("unapprove upscale fsr1_half");
	assert(chosen("fsr1")); // unapproved: today's appearance stays
	say("approve upscale fsr1_half");
	assert(chosen("fsr1_half"));
	say("fail upscale fsr1_half");
	assert(chosen("fsr1"));
	dispatcher_free(core);
	puts("UPSCALE_HALF_POLICY_PASS");
}
