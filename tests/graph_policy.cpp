// Link with dispatcher/src/dispatcher.cpp. All measurements here are synthetic.
#include "../binding/upscale_jobs.h"
#include "../binding/adaptive_graph.h"
#include "../../dispatcher/include/dispatcher.h"
#include <cassert>
#include <cstdio>
#include <string>

int main() {
	Dispatcher *core = dispatcher_new();
	auto say = [core](const char *line) { return std::string(dispatcher_say(core, line)); };
	auto chosen = [&](const char *name) { return say("decide") == std::string("use upscale ") + name + "\n"; };
	say("machine key=M api=vulkan has=forward_plus,mesa_handoff");
	assert(say(adaptive::upscale_jobs).empty());
	assert(chosen("off"));
	assert(say(adaptive::scaled_jobs).empty());
	say("approve upscale fsr2");
	assert(chosen("fsr1"));
	// Most frames are cheap, but two out of every 30 miss the display.
	// Do not give a temporal provider the job on the median alone.
	using Trial = adaptive::Graph::Trial;
	std::vector<double> slow_tail(Trial::frames, 1);
	slow_tail[0] = 22;
	slow_tail[7] = 25;
	assert(Trial::viewport_p95(slow_tail) == 22);
	auto bad = slow_tail;
	bad[4] = NAN;
	assert(Trial::viewport_p95(bad) < 0);
	bad[4] = -1;
	assert(Trial::viewport_p95(bad) < 0);
	bad.pop_back();
	assert(Trial::viewport_p95(bad) < 0);
	for (int i = 0; i < 3; ++i) {
		say("sample upscale fsr1 gpu=3");
		const std::string line = "sample upscale fsr2 gpu=" + std::to_string(Trial::viewport_p95(slow_tail));
		say(line.c_str());
	}
	assert(chosen("fsr1"));
	say("machine key=N api=vulkan has=forward_plus,mesa_handoff");
	assert(say("sample upscale metalfx_temporal gpu=1").starts_with("error:"));
	say("picture upscale metalfx_temporal score=66 moving");
	for (int i = 0; i < 3; ++i) {
		say("sample upscale fsr1 gpu=3\nsample upscale fsr2 gpu=2\nsample upscale metalfx_temporal gpu=1");
	}
	assert(chosen("fsr2"));
	say("handoff metalfx 0.1");
	assert(chosen("fsr1")); // Keep today's appearance until the winner is approved.
	say("approve upscale metalfx_temporal");
	assert(chosen("metalfx_temporal"));
	say("handoff metalfx 1.5");
	assert(chosen("fsr2"));
	say("handoff metalfx 0.1\nfail upscale metalfx_temporal");
	assert(chosen("fsr2"));
	const std::string saved = say("keep");
	say("machine key=other_size api=vulkan has=forward_plus,mesa_handoff");
	say(saved.c_str());
	assert(chosen("fsr1"));
	dispatcher_free(core);
	puts("GRAPH_POLICY_PASS");
}
