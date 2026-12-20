// The display-scaler provider in the adaptive graph (R-0670). Synthetic measurements.
// c++ -std=c++20 studio/tests/display_policy.cpp dispatcher/src/dispatcher.cpp -Idispatcher/include
#include "../binding/display_scaler.h"
#include "../binding/upscale_jobs.h"
#include "../../dispatcher/include/dispatcher.h"
#include <cassert>
#include <cstdio>
#include <string>

int main() {
	using namespace display_scaler;
	// Route: the HUD stays native, so only hardware that blends planes itself qualifies.
	assert(route({true, true, false}, true) == Route::Planes);  // Pi 5 HVS
	assert(route({false, false, true}, true) == Route::None);   // Haswell: fitter only
	assert(route({false, false, true}, false) == Route::Pipe);  // only if the HUD may be scaled
	assert(route({true, false, true}, true) == Route::None);    // no alpha plane above

	// Qualifier: two seconds of zero-copy frames on both surfaces grant the capability.
	Qualifier q;
	for (int i = 0; i < Qualifier::need - 1; i++) assert(q.frame({true, true}).empty());
	assert(!q.has());
	assert(q.frame({true, false}).empty()); // one composited HUD frame restarts the count
	for (int i = 0; i < Qualifier::need - 1; i++) q.frame({true, true});
	assert(!q.has());
	assert(q.frame({true, true}).empty());
	assert(q.has() && std::string(q.capability()) == ",display_planes");
	assert(q.frame({true, true, false}).empty()); // a discarded frame says nothing

	Dispatcher *core = dispatcher_new();
	auto say = [core](const std::string &line) { return std::string(dispatcher_say(core, line.c_str())); };
	auto chosen = [&](const char *name) { return say("decide") == std::string("use upscale ") + name + "\n"; };

	// Without the capability nothing changes, and the provider cannot even be timed.
	say("machine key=plain api=vulkan has=lean");
	assert(say(adaptive::upscale_jobs).empty());
	assert(chosen("off"));
	say("sample upscale display gpu=1 score=70");
	assert(chosen("off"));

	// Granted, but its picture is unknown: a sample without a score is refused.
	say(std::string("machine key=pi api=vulkan has=lean") + q.capability());
	assert(say(adaptive::scaled_jobs).empty());
	assert(say("sample upscale display gpu=1").starts_with("error:"));
	assert(chosen("fsr1"));

	// Scored on this machine and clearly cheaper with a picture at least as good: it wins once approved.
	for (int i = 0; i < 3; i++) {
		say("sample upscale fsr1 gpu=14 score=65.3");
		say("sample upscale display gpu=11.5 score=66");
	}
	const std::string waiting = say("decide");
	say("approve upscale display");
	assert(chosen("display"));

	// A worse picture never wins on time alone.
	say("machine key=pi-worse api=vulkan has=lean,display_planes");
	say(adaptive::scaled_jobs);
	for (int i = 0; i < 3; i++) {
		say("sample upscale fsr1 gpu=14 score=65.3");
		say("sample upscale display gpu=6 score=55");
	}
	say("approve upscale display");
	assert(chosen("fsr1"));

	// The compositor starts copying (a popup, a recording): the provider fails, the graph falls back.
	say(std::string("machine key=pi api=vulkan has=lean") + q.capability());
	say(adaptive::scaled_jobs);
	for (int i = 0; i < 3; i++) {
		say("sample upscale fsr1 gpu=14 score=65.3");
		say("sample upscale display gpu=11.5 score=66");
	}
	say("approve upscale display");
	assert(chosen("display"));
	const std::string fail = q.frame({false, true});
	assert(fail == "fail upscale display" && !q.has());
	say(fail);
	assert(chosen("fsr1"));
	assert(q.frame({true, true}).empty() && !q.has()); // not again until something changes
	dispatcher_free(core);
	printf("DISPLAY_POLICY_PASS waiting_before_approval=%s", waiting.c_str());
}
