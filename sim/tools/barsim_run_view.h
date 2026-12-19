// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// barsim_run --view=ALLYTEAM[,budget]: makes the client's view of every frame (view.h)
// and a thin client's stream (view_stream.h) beside the match, decodes the stream,
// and reports what they cost and how far the decoded view is from the truth.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "barsim/profile.h"
#include "barsim/sim.h"
#include "barsim/view.h"
#include "barsim/view_stream.h"

namespace barsim {

struct ViewBench {
	bool on = false;
	int allyTeam = 0;
	ViewPublisher publisher;
	ViewServer server;
	ViewClient client;
	ViewFrame drawn;
	std::vector<uint8_t> taken;
	std::vector<size_t> sizes;
	uint64_t rows = 0, looks = 0, seen = 0, frames = 0, shots = 0, waiting = 0;
	double errorSum = 0.0, errorMax = 0.0;
	uint64_t errorCount = 0;
	int from = 0;

	void Start(const char* text) {
		on = true;
		int budget = 4096, every = 3;
		std::sscanf(text, "%d,%d,%d,%d", &allyTeam, &budget, &every, &from);
		ViewStreamConfig config;
		config.bytesPerMessage = size_t(budget);
		config.everyFrames = every;
		publisher.builder.Reset(allyTeam);
		ViewFocus focus;
		focus.x = focus.z = 3600.0f; focus.nearRange = 700.0f; focus.farRange = 1600.0f;
		publisher.builder.SetFocus(focus);
		server.Reset(allyTeam, config);
		server.SetFocus(focus);
	}
	void Frame(const Sim& sim) {
		if (!on) return;
		{
			BARSIM_ZONE("view: publish (step thread)");
			publisher.Publish(sim);
		}
		{
			// what is left for the drawing thread: the arrays as bytes
			BARSIM_ZONE("view: take (main thread)");
			const ViewFrame* v = publisher.Take();
			const size_t n = v->units.size() * sizeof(ViewUnit) + v->projectiles.size() * sizeof(ViewProjectile);
			if (taken.size() < n) taken.resize(n);
			if (!v->units.empty()) std::memcpy(taken.data(), v->units.data(), v->units.size() * sizeof(ViewUnit));
			if (!v->projectiles.empty()) std::memcpy(taken.data() + v->units.size() * sizeof(ViewUnit), v->projectiles.data(), v->projectiles.size() * sizeof(ViewProjectile));
			if (sim.Frame() >= from) {
				rows += v->units.size(); seen += uint64_t(v->seen); shots += v->projectiles.size(); ++frames;
				for (const uint8_t l : v->look) looks += l;
			}
		}
		lockstep::Bytes body;
		bool made;
		{
			BARSIM_ZONE("view: server message");
			made = server.Frame(sim, body);
		}
		if (made) {
			BARSIM_ZONE("view: client decodes");
			if (!client.Apply(body.data(), body.size())) std::fprintf(stderr, "BARSIM_VIEW malformed at frame %d\n", sim.Frame());
		}
		if (made && sim.Frame() >= from) { sizes.push_back(body.size()); waiting += server.Waiting(); }
		{
			BARSIM_ZONE("view: client draws");
			client.Draw(sim.Frame(), drawn);
		}
		if (sim.Frame() < from) return;
		for (const ViewUnit& u : drawn.units) {
			const Unit* truth = sim.GetUnit(server.HandleToUnit(uint32_t(u.id)));
			if (truth == nullptr || u.sight != VIEW_LOS) continue;
			const double e = std::hypot(double(u.x - truth->pos.x), double(u.z - truth->pos.z));
			errorSum += e;
			errorMax = std::max(errorMax, e);
			++errorCount;
		}
	}
	void Report() {
		if (!on || frames == 0 || sizes.empty()) return;
		std::vector<size_t> s = sizes;
		std::sort(s.begin(), s.end());
		size_t sum = 0;
		for (const size_t v : s) sum += v;
		const double seconds = double(frames) / 30.0;
		std::fprintf(stderr, "BARSIM_VIEW seen=%.0f rows=%.0f looks=%.1f projectiles=%.0f a frame; stream: %.1f KB/s, message p50=%zu p95=%zu max=%zu bytes, %.1f waiting; place error mean=%.2f max=%.1f elmos\n",
		             double(seen) / double(frames), double(rows) / double(frames), double(looks) / double(frames), double(shots) / double(frames), double(sum) / 1024.0 / seconds,
		             s[s.size() / 2], s[s.size() * 95 / 100], s.back(), double(waiting) / double(sizes.size()), errorCount ? errorSum / double(errorCount) : 0.0, errorMax);
	}
};

}  // namespace barsim
