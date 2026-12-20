// Link with dispatcher/src/dispatcher.cpp. R-0670 merge check: every upscale line from the three lanes
// (temporal/fused, fp16, display) loads together, each impl is known to the dispatcher, it works exactly
// where its needs are met, and on a machine that has them it can win the job once measured and approved.
// Synthetic times and scores; the real ones are in the lanes' own checks.
#include "../binding/upscale_jobs.h"
#include "../../dispatcher/include/dispatcher.h"
#include <cassert>
#include <cstdio>
#include <set>
#include <sstream>
#include <string>
#include <vector>

struct Line {
	std::string name;
	std::set<std::string> needs;
	bool temporal = false, ours = false;
	std::string api;
};

static std::vector<Line> impls_of(const char *text) {
	std::vector<Line> out;
	std::istringstream in(text);
	for (std::string row; std::getline(in, row);) {
		std::istringstream words(row);
		std::string verb, w;
		words >> verb;
		if (verb != "impl") continue;
		Line l;
		words >> l.name;
		while (words >> w) {
			if (w == "temporal") l.temporal = true;
			else if (w == "ours") l.ours = true;
			else if (w.rfind("api=", 0) == 0) l.api = w.substr(4);
			else if (w.rfind("needs=", 0) == 0) {
				std::istringstream list(w.substr(6));
				for (std::string n; std::getline(list, n, ',');) l.needs.insert(n);
			}
		}
		out.push_back(l);
	}
	return out;
}

int main() {
	Dispatcher *core = dispatcher_new();
	auto say = [core](const std::string &line) { return std::string(dispatcher_say(core, line.c_str())); };
	const std::vector<Line> full = impls_of(adaptive::upscale_jobs), scaled = impls_of(adaptive::scaled_jobs);

	// Every lane's impl is present, off comes first and the display scaler last, and no line but
	// Codex's three base lines names the forward_plus renderer (R-0681).
	const std::vector<std::string> want = {"off", "fsr1", "fsr1_half", "sgsr1", "sgsr1_fused", "bilinear_fused", "fsr2",
										   "metalfx_temporal", "sgsr2", "sgsr2_3pass", "sgsr2_fused", "display"};
	assert(full.size() == want.size());
	for (size_t i = 0; i < want.size(); ++i) assert(full[i].name == want[i]);
	assert(scaled.front().name == "off" && scaled.back().name == "display" && scaled.size() == 10);
	const std::set<std::string> base = {"fsr1", "fsr2", "metalfx_temporal"};
	for (const Line &l : full) assert(!l.needs.count("forward_plus") || base.count(l.name));
	for (const Line &l : scaled) assert(!l.needs.count("forward_plus"));
	// Spatial before temporal before display, in both jobs.
	for (const auto *list : {&full, &scaled}) {
		int stage = 0; // 0 off, 1 spatial, 2 temporal, 3 display
		for (const Line &l : *list) {
			int s = l.name == "off" ? 0 : l.name == "display" ? 3 : l.temporal ? 2 : 1;
			assert(s >= stage);
			stage = s;
		}
	}

	const std::vector<std::string> machines = {
		"lean", "forward_plus", "compute", "float16", "compute,float16", "forward_plus,compute,float16", "studio_sgsr", "fused_post",
		"studio_sgsr,studio_sgsr2,fused_post", "display_planes", "full_size", "forward_plus,mesa_handoff",
		"lean,forward_plus,compute,float16,studio_sgsr,studio_sgsr2,fused_post,display_planes,full_size,mesa_handoff"};
	int checks = 0, wins = 0;
	for (size_t m = 0; m < machines.size(); ++m) {
		std::set<std::string> has;
		{
			std::istringstream list(machines[m]);
			for (std::string n; std::getline(list, n, ',');) has.insert(n);
		}
		auto meets = [&](const Line &l) {
			for (const std::string &n : l.needs)
				if (!has.count(n)) return false;
			return true;
		};
		// Both jobs load without an error and decide today's choice; each impl works exactly where its needs are met.
		say("machine key=full" + std::to_string(m) + " api=vulkan has=" + machines[m]);
		assert(say(adaptive::upscale_jobs).empty());
		assert(say("decide") == "use upscale off\n");
		for (const Line &l : full) {
			assert((say("works upscale " + l.name) == "yes\n") == meets(l));
			++checks;
		}
		assert(say(adaptive::scaled_jobs).empty());
		assert(say("decide") == "use upscale fsr1\n");
		for (const Line &l : scaled) {
			assert((say("works upscale " + l.name) == "yes\n") == meets(l));
			++checks;
		}
		// Selectable: each impl of the scaled job, clearly cheaper with a better (moving) picture and
		// approved, wins where its needs are met and never where they are not.
		for (const Line &l : scaled) {
			if (l.name == "fsr1") continue;
			say("machine key=win" + std::to_string(m) + "_" + l.name + " api=vulkan has=" + machines[m]);
			assert(say(adaptive::scaled_jobs).empty());
			for (int i = 0; i < 3; ++i) {
				assert(say("sample upscale fsr1 gpu=3 score=60 moving").empty());
				assert(say("sample upscale " + l.name + " gpu=0.5 score=90 moving").empty());
			}
			say("approve upscale " + l.name);
			const std::string got = say("decide");
			assert(got.rfind("error", 0) != 0);
			assert((got == "use upscale " + l.name + "\n") == meets(l));
			if (meets(l)) ++wins;
			else assert(got == "use upscale fsr1\n");
			say("unapprove upscale " + l.name);
			++checks;
		}
	}
	// A machine with everything can choose every scaled impl but fsr1 (which is today's).
	assert(wins >= (int)scaled.size() - 1);
	dispatcher_free(core);
	printf("UPSCALE_LINES_CHECK_PASS machines=%zu checks=%d wins=%d\n", machines.size(), checks, wins);
}
