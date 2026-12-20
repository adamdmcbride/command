// Link with dispatcher/src/dispatcher.cpp. R-0670: the SGSR providers and their fused forms in the
// upscale job. They need a runtime that says it has them (studio_sgsr, fused_post); until then the
// graph keeps today's choices, and once it has them it chooses by measurement only.
// The times are the Iris 5100's, 1280 x 720 into 1920 x 1080 (studio/upscale/bench, R-0670); the
// pictures are upscale_jobs.h's own.
#include "../binding/upscale_jobs.h"
#include "../../dispatcher/include/dispatcher.h"
#include <cassert>
#include <cstdio>
#include <string>

int main() {
	Dispatcher *core = dispatcher_new();
	auto say = [core](const std::string &line) { return std::string(dispatcher_say(core, line.c_str())); };
	auto chosen = [&](const char *name) { return say("decide") == std::string("use upscale ") + name + "\n"; };
	const char *ours[] = {"sgsr1", "sgsr1_fused", "bilinear_fused", "sgsr2", "sgsr2_3pass", "sgsr2_fused"};
	const std::string iris = "sample upscale fsr1 gpu=4.6\nsample upscale sgsr1 gpu=2.0\nsample upscale sgsr1_fused gpu=1.6\n"
							 "sample upscale bilinear_fused gpu=0.7\nsample upscale sgsr2 gpu=7.6\nsample upscale sgsr2_3pass gpu=8.8\n"
							 "sample upscale sgsr2_fused gpu=6.0";

	// A machine without the passes: they cannot take the job, whatever they measure.
	say("machine key=A api=vulkan has=compute,storage_images,sampled_images_48");
	assert(say(adaptive::upscale_jobs).empty());
	assert(chosen("off"));
	for (int i = 0; i < 3; ++i)
		for (const char *name : ours) assert(say(std::string("sample upscale ") + name + " gpu=0.1\napprove upscale " + name).empty());
	assert(chosen("off"));
	assert(say(adaptive::scaled_jobs).empty());
	assert(chosen("fsr1"));
	for (const char *name : ours) say(std::string("unapprove upscale ") + name);

	// With the passes, nothing changes without a measurement (no default by hand), nor before the
	// owner has seen the winner.
	say("machine key=B api=vulkan has=compute,storage_images,sampled_images_48,studio_sgsr,studio_sgsr2,fused_post");
	assert(say(adaptive::scaled_jobs).empty());
	assert(chosen("fsr1"));
	for (int i = 0; i < 3; ++i) say(iris);
	assert(chosen("fsr1"));
	// SGSR 1 is the clearly better picture; inside the post pass it is the same picture, cheaper.
	// Bilinear in the post pass is cheaper still, but a worse picture; SGSR 2 over 4 ms is out of the budget.
	say("approve upscale sgsr1_fused");
	assert(chosen("sgsr1_fused"));
	// It fails here: the next by measurement, not by name.
	say("approve upscale sgsr1\nfail upscale sgsr1_fused");
	assert(chosen("sgsr1"));

	// A temporal one without a moving-picture score never takes the job.
	say("machine key=C api=vulkan has=compute,storage_images,sampled_images_48,studio_sgsr,studio_sgsr2,fused_post");
	assert(say(adaptive::scaled_jobs).empty());
	say("picture upscale sgsr2 score=99");
	for (int i = 0; i < 3; ++i) say("sample upscale fsr1 gpu=3\nsample upscale sgsr2 gpu=0.5");
	say("approve upscale sgsr2");
	assert(!chosen("sgsr2"));
	// With one, it may (on a machine whose samples are all of the moving picture).
	say("machine key=D api=vulkan has=compute,storage_images,sampled_images_48,studio_sgsr,studio_sgsr2,fused_post");
	assert(say(adaptive::scaled_jobs).empty());
	say("picture upscale sgsr2 score=99 moving");
	for (int i = 0; i < 3; ++i) say("sample upscale fsr1 gpu=3\nsample upscale sgsr2 gpu=0.5");
	assert(chosen("sgsr2"));
	dispatcher_free(core);
	puts("UPSCALE_JOBS_CHECK_PASS");
}
