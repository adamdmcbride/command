// binding/steady.h on made-up machines. `clang++ -std=c++20 tests/steady.cpp -o /tmp/x && /tmp/x`: says what is wrong, or nothing.
#include "../binding/adaptive_graph.h"
#include "../binding/draw_pacing.h"
#include "../binding/light_slice.h"

#include <cmath>
#include <string_view>
#include <cstdio>
#include <functional>

namespace {
int wrong = 0;
void must(bool holds, const char *what, const Steady &s, int changes) {
	if (!holds) {
		wrong++;
		int down = 0;
		for (auto &one : s.steps) {
			down += one.down;
		}
		printf("wrong: %s (rate %zu, %d steps down, %d changes)\n", what, s.rate, down, changes);
	}
}

struct Machine {
	Steady s;
	double at = 10, hz;
	int changes = 0, rate_changes = 0;
	explicit Machine(double screen) : hz(screen) {
		s.rates.clear();
		for (int part = 1; screen / part >= 29; part++) {
			s.rates.push_back(1000 * part / screen);
			s.most_looks = screen / part >= 50 ? part - 1 : s.most_looks;
		}
		for (int i = 0; i < 6; i++) {
			Steady::Step one;
			one.kind = i % 2;
			one.cpu = i % 2;
			s.steps.push_back(one);
		}
	}
	int down() const {
		int n = 0;
		for (auto &one : s.steps) {
			n += one.down;
		}
		return n;
	}
	// `gpu` and `cpu`: milliseconds with so many steps down
	void run(double seconds, const std::function<double(const Steady &)> &gpu, double cpu) {
		const double end = at + seconds;
		while (at < end) {
			const double g = gpu(s), work = std::max(g, cpu), target = s.rates[s.rate], tick = 1000 / hz;
			const double whole = std::max(target, std::ceil(work / tick - 0.02) * tick);
			at += whole / 1000;
			const size_t was = s.rate;
			changes += s.frame({ at, whole, cpu, g });
			rate_changes += was != s.rate;
		}
	}
};
double each(const Steady &s, double worth) {
	double all = 0;
	for (auto &one : s.steps) {
		all += one.down ? worth : 0;
	}
	return all;
}

void adaptive_owners() {
	using namespace adaptive;
	Graph g;
	g.rates = { 1000.0 / 60 };
	double at = 0;
	auto load = [&](int count, double cpu, double gpu) {
		int changed = 0;
		for (int i = 0; i < count; ++i) {
			at += 0.04;
			changed += g.frame({ at, 40, cpu, gpu });
		}
		return changed;
	};
	auto untouched = [&]() {
		return g.lowest(SIZE, 1) == 1 && g.lowest(FAR, 0) == 0 && g.lowest(SHADOWS, 1) == 1 &&
				g.lowest(MIRRORS, 1) == 1 && g.lowest(CORNERS, 1) == 1;
	};
	const Claims match{ true, true, true };
	g.sync(match, 1920, 1080, at);
	int trials = 0;
	for (int i = 0; i < 150; ++i) {
		trials += load(1, 2, 40);
		if (!untouched()) {
			must(false, "a live match owns its view even at native scale", g, trials);
			break;
		}
	}
	must(trials == 2 && g.lowest(EFFECTS, 1) == 1, "Studio may try its own particles and undo an ineffective cut", g, trials);
	must(!g.sync(match, 1920, 1080, at), "one of two matches leaving does not release the other", g, trials);
	g.sync({}, 1920, 1080, at);
	must(load(8, 2, 40) == 0 && untouched(), "handback requires fresh samples", g, trials);
	load(25, 2, 40);
	must(g.lowest(SIZE, 1) < 1 && g.lowest(FAR, 0) > 0, "Studio can adapt again after the last owner exits", g, trials);
	g.sync({}, 1920, 1080, at, true);
	must(untouched() && load(8, 2, 40) == 0, "a calibration returning the same view cancels the interrupted trial", g, trials);
	load(25, 2, 40);
	g.sync({ false, false, true }, 1920, 1080, at);
	must(untouched(), "a size claim cancels the whole unfinished mixed trial", g, trials);
	load(33, 2, 40);
	must(g.lowest(SIZE, 1) == 1 && g.lowest(FAR, 0) > 0 && g.lowest(SHADOWS, 1) < 1,
			"a size-only provider yields the other controls", g, trials);
	g.sync({ true, false, false }, 1920, 1080, at);
	load(33, 2, 40);
	must(g.lowest(SHADOWS, 1) == 1 && g.lowest(SIZE, 1) < 1, "a subviewport owns the atlas without claiming the root", g, trials);
	g.sync(match, 1920, 1080, at);
	for (const auto &step : g.steps) {
		if (step.kind != EFFECTS) {
			must(!step.available && !step.down && !step.gain && !step.useless_until, "no savings or penalties survive transfer", g, trials);
		}
	}
	g.sync({}, 1280, 720, at);
	load(33, 40, 3);
	must(g.lowest(SHADOWS, 1) < 1 && g.lowest(FAR, 0) == 0 && g.lowest(SIZE, 1) == 1,
			"CPU pressure uses only CPU-relevant controls after release", g, trials);
}

void resolution_steps() {
	using namespace adaptive;
	Graph g;
	auto count = [&]() {
		return std::count_if(g.steps.begin(), g.steps.end(), [](const auto &s) { return s.kind == SIZE && s.available; });
	};
	g.sync({}, 1280, 720, 0);
	must(count() == 0, "no scale savings at minimum output", g, 0);
	g.sync({}, 1600, 900, 1);
	must(count() == 2, "only one request for the 0.8 clamp", g, 0);
	g.sync({}, 1920, 1080, 2);
	must(count() == 4, "1080p has four distinct reductions", g, 0);
	Graph low;
	low.world_floor = world_resolution::Floor::Low;
	low.sync({}, 1920, 1080, 0);
	auto low_count = [&]() {
		return std::count_if(low.steps.begin(), low.steps.end(), [](const auto &s) { return s.kind == SIZE && s.available; });
	};
	must(low_count() == 5, "low tier includes 540p at 1080p output", low, 0);
	low.sync({}, 1920, 720, 1);
	must(low_count() == 0, "low tier stays native at 720 lines", low, 1);
	low.sync({ false, false, true }, 1920, 1080, 2);
	must(low_count() == 0, "client size claim wins on resize", low, 2);
	low.sync({}, 1920, 1080, 3);
	must(low_count() == 5, "release restores low tier steps", low, 3);
	g.sync({}, 3840, 2160, 3);
	must(count() == 5, "all five reductions fit at 4K", g, 0);
	for (auto &step : g.steps) {
		if (step.kind == SIZE) {
			step.down = true;
			step.gain = 1;
		}
	}
	g.sync({}, 1280, 720, 4);
	must(count() == 0 && g.lowest(SIZE, 1) == 0.5, "temporary clamp preserves a proven request", g, 0);
	g.sync({ false, false, true }, 1280, 720, 5);
	g.sync({ false, false, true }, 3840, 2160, 6);
	must(count() == 0 && g.lowest(SIZE, 1) == 1, "a pin survives a resize and clears old reductions", g, 0);
	g.sync({}, 3840, 2160, 7);
	must(count() == 5 && g.lowest(SIZE, 1) == 1, "release begins at full quality", g, 0);
}

void studio_frames() {
	using namespace adaptive;
	using Decision = Graph::Decision;
	Graph graph;
	Graph::Input in{ { 0, 40, 2, 40 }, {}, 1920, 1080, 1, 60, 60, false, false };
	int cap = 60;
	auto draw = [&]() {
		in.timing.at += 0.04;
		return graph.submit(in, cap);
	};
	auto trial = [&]() {
		for (int i = 0; i < 140; ++i) {
			if (draw() == Decision::Adjust) {
				return graph.lowest(SIZE, 1) < 1;
			}
		}
		return false;
	};
	auto reset = [&]() {
		return draw() == Decision::Reconcile && graph.lowest(SIZE, 1) == 1 &&
				graph.lowest(FAR, 0) == 0 && draw() == Decision::Hold;
	};
	must(reset() && graph.rates.size() == 1, "first submission establishes output and manual cap", graph, 0);
	for (int i = 0; i < 75; ++i) {
		draw();
	}
	must(graph.calls == 77 && graph.adjustments == 0, "loading submits frames without tuning", graph, 0);
	must(trial(), "a sustained miss triggers a Studio trial", graph, 0);
	in.scene++;
	must(reset(), "a new scene drops unfinished reductions", graph, 0);
	must(trial(), "the new scene can tune independently", graph, 0);
	in.max_fps = 50;
	must(reset() && cap == 50 && graph.rates[0] == 20, "a new cap cancels a pending trial", graph, 0);
	must(trial(), "the new budget can tune", graph, 0);
	in.interrupted = true;
	must(draw() == Decision::Reconcile && graph.lowest(SIZE, 1) == 1, "calibration interrupts tuning", graph, 0);
	in.interrupted = false;
	in.max_fps = 0;
	in.owners = { true, true, true };
	must(reset() && graph.rates.size() == 1, "a game takes the view and pacing together", graph, 0);
	in.owners = {};
	must(reset() && graph.rates.size() == 2 && graph.adjustments == 3, "returning ownership is not a quality trial", graph, 0);
}

void rate_owner() {
	for (bool manual : { false, true }) {
		adaptive::Graph g;
		int observed = 30;
		g.rate = 1;
		g.sync({ true, true, true }, 1920, 1080, 1);
		g.handoff_rate(observed, 30, 60, false);
		must(g.rates.size() == 1 && g.rate == 0, "no competing pacing during a match", g, 0);
		if (manual) {
			g.sync_rate(observed, 45, 60, false, 2);
			g.sync_rate(observed, 30, 60, false, 3);
		}
		g.sync({}, 1920, 1080, 4);
		g.handoff_rate(observed, 30, 60, false);
		must(manual ? g.rates.size() == 1 && g.rate == 0 : g.rates.size() == 2 && g.rate == 1,
				"only native caps resume automatic pacing", g, 0);
	}
}

// Path-traced lighting's budget steps exist only while it runs, survive a resize, and go back to full when it stops.
void path_light_steps() {
	using namespace adaptive;
	Graph g;
	auto offered = [&] {
		int n = 0;
		for (size_t i = 0; i < g.steps.size(); ++i) n += Graph::ladder[i].kind == PATH_LIGHT && g.steps[i].available;
		return n;
	};
	must(offered() == 0 && g.lowest(PATH_LIGHT, 1) == 1, "no path-light steps before it runs", g, 0);
	g.offer_path_light(true);
	must(offered() == 2, "both path-light steps offered while it runs", g, 0);
	g.sync({}, 1920, 1080, 1);
	must(offered() == 2, "and still after a resize", g, 0);
	for (size_t i = 0; i < g.steps.size(); ++i) {
		if (Graph::ladder[i].kind == PATH_LIGHT) g.steps[i].down = true;
	}
	must(g.lowest(PATH_LIGHT, 1) == 0.25, "the lowest step taken is the budget share", g, 0);
	g.offer_path_light(false);
	must(offered() == 0 && g.lowest(PATH_LIGHT, 1) == 1, "stopping takes the steps back to full", g, 0);
}
} // namespace

void task_routing() {
	using G = adaptive::Graph;
	using U = G::Upscale;
	G g;
	auto route = [](float scale, bool full, bool same, bool offered, const char *winner = "metalfx_temporal") {
		return G::upscale(scale, full, same, offered, winner);
	};
	must(route(1, true, true, true) == U::NativeSize, "no upscaling at full size", g, 0);
	must(route(.67f, false, true, true) == U::Linear, "small devices keep their portable path", g, 0);
	must(route(.67f, true, true, false) == U::Fsr1, "missing encoder", g, 0);
	must(route(.67f, true, false, true) == U::Fsr1, "stale output", g, 0);
	must(route(.77f, true, true, true) == U::Fsr1, "different internal scale", g, 0);
	must(route(.67f, true, true, true, "off") == U::Fsr1, "no qualified winner", g, 0);
	must(route(.67f, true, true, true, "fsr2") == U::Fsr2, "portable temporal winner", g, 0);
	must(route(.67f, true, true, true) == U::MetalFX, "native temporal winner", g, 0);
	const G::Trial before{ 50, 2, 10 }, after{ 98, 2, 15 };
	must(after.completed(before, 68, .12, 1), "measured on the current device", g, 0);
	must(!after.completed(after, 98, .12, 1), "old counters cannot certify a trial", g, 0);
	must(!G::Trial{ 80, 2, 15 }.completed(before, 70, .12, 1), "20 warmups and 10 draws cannot certify 30 timed frames", g, 0);
	must(!G::Trial{ 98, 3, 15 }.completed(before, 68, .12, 1), "a fallback is never credited to MetalFX", g, 0);
	must(!G::Trial{ 98, 2, 12 }.completed(before, 68, .12, 1), "three fresh samples required", g, 0);
	must(!after.completed(before, 68, -1, 1) && !after.completed(before, 68, NAN, 1) &&
			!after.completed(before, 68, .12, 0), "no unmeasured handoff", g, 0);
}

void geometry_choices() {
	using namespace adaptive;
	Graph graph;
	auto &c = graph.geometry;
	Graph::Input in{ { 0, 16.67, 3, 6 }, {}, 1920, 1080, 1, 60, 60, false, false, true, 0, 1 };
	int cap = 60;
	auto draw = [&](double sample = 0) {
		in.geometry_ms = sample;
		in.timing.at += in.timing.whole / 1000;
		graph.submit(in, cap);
	};
	auto window = [&](double ms, double tail = 0) {
		const auto epoch = c.epoch;
		draw(0);
		draw(200);
		draw(200);
		for (int i = 0; i < 8; ++i) draw(ms);
		must(c.measuring() && epoch == c.epoch, "missing and warmup samples do not count", graph, 0);
		draw(ms + tail);
		must(epoch != c.epoch, "each completed sample window gets a new timestamp tag", graph, 0);
	};
	auto start = [&]() {
		for (int i = 0; i < 200 && !c.measuring(); ++i) draw();
		must(c.measuring() && !c.alternate(), "establish the tiled baseline", graph, 0);
	};
	for (int i = 0; i < 170; ++i) draw();
	must(!c.active(), "do not tune while loading", graph, 0);
	start();
	window(6);
	must(c.alternate(), "test a separate pass on this device", graph, 0);
	window(4);
	window(4);
	must(!c.alternate(), "repeat baseline in reverse order", graph, 0);
	window(6);
	must(!c.measuring() && c.alternate() && c.comparisons == 1 && c.baseline_ms == 6 && c.alternate_ms == 4 &&
			graph.adjustments == 0, "a repeatable gain chooses split at unchanged quality", graph, 0);
	draw(-1);
	must(!c.active(), "a newly required attachment immediately cancels the choice", graph, 0);
	++in.camera;
	start();
	window(6); window(5.9); window(5.9); window(6);
	must(!c.active() && c.comparisons == 2, "a near tie keeps the tiled path", graph, 0);
	++in.camera;
	start();
	window(7); window(6); window(5); window(4);
	must(!c.active(), "a one-way workload trend cannot choose split", graph, 0);
	++in.scene;
	start();
	window(6); window(4, 3); window(4); window(6);
	must(!c.active(), "do not trade a worse tail for a lower median", graph, 0);
	++in.scene;
	start();
	window(6);
	++in.camera;
	draw(4);
	must(!c.active(), "a camera cut cancels a partial comparison", graph, 0);
	start();
	window(6);
	++in.width;
	draw(4);
	must(!c.active(), "resize cancels a partial comparison", graph, 0);
	start();
	window(6);
	in.owners.size = true;
	for (int i = 0; i < 250; ++i) draw(4);
	must(!c.active(), "external scale holds its own layout", graph, 0);
	in.owners.size = false;
	in.hold_rate = true;
	for (int i = 0; i < 250; ++i) draw(4);
	must(!c.active(), "fixed runs never compare", graph, 0);
	in.hold_rate = false;
	start();
	for (int i = 0; i < 125; ++i) draw();
	must(!c.active(), "missing GPU queries time out", graph, 0);
	++in.scene;
	start();
	window(6);
	in.timing.whole = in.timing.gpu = 30;
	draw(30);
	draw(30);
	must(!c.active(), "two misses interrupt a trial", graph, 0);
	for (int i = 0; i < 27; ++i) draw(30);
	must(graph.adjustments && !c.active(), "sustained misses still reach the quality ladder", graph, 0);
	in.timing.whole = 50;
	in.timing.gpu = 6;
	in.max_fps = 20;
	draw();
	start();
	window(6); window(4); window(4); window(6);
	must(c.alternate() && !c.measuring(), "a 20 FPS cap allows time for delayed GPU queries", graph, 0);
	in.max_fps = 10;
	in.timing.whole = 100;
	for (int i = 0; i < 70; ++i) draw();
	must(!c.active(), "very low caps keep the default without a prolonged comparison", graph, 0);
	PassChoice retries;
	for (double time : { 0., 10.1 }) {
		retries.observe({ time, 16, 3, 5 }, 16.67, 0, true);
		must(retries.measuring(), "a cold pipeline gets one retry", graph, 0);
		for (int i = 1; i <= 2; ++i) retries.observe({ time + i * .03, 30, 3, 28 }, 16.67, 28, true);
	}
	retries.observe({ 25, 16, 3, 5 }, 16.67, 0, true);
	must(!retries.active() && retries.budget_stops == 2, "repeated stalls back off", graph, 0);
	retries.observe({ 71, 16, 3, 5 }, 16.67, 0, true);
	must(retries.measuring(), "recheck after a minute", graph, 0);
	// A single long frame used to disappear among the discarded warmup
	// frames. Even a different task must wait before trying another switch.
	Graph burst;
	Graph::Input live{ { 0, 16, 3, 5 }, {}, 1280, 720, 7, 60, 60, false, false };
	live.studio = live.compare_geometry = live.compare_lighting = true;
	live.passes.data = Passes::TILE | Passes::LISTS;
	cap = 60;
	auto submit = [&](double whole, double gpu = 5) {
		live.timing.at += whole / 1000;
		live.timing.whole = whole;
		live.timing.gpu = gpu;
		live.geometry_ms = live.lighting_ms = 5;
		burst.submit(live, cap);
	};
	for (int i = 0; i < 210 && !burst.geometry.measuring(); ++i) submit(16);
	must(burst.geometry.measuring(), "eligible geometry trial started", burst, 0);
	{
		adaptive::FrameContinuity events;
		must(events.ready() && !events.resume(), "normal frames stay continuous", burst, 0);
		for (int event = 0; event < 2; ++event) {
			auto trial = burst;
			auto sample = live;
			if (event == 0) {
				events.focus(false);
				must(!events.ready() && !events.resume(), "a covered interval cannot consume the restart", trial, 0);
				events.focus(true);
			} else {
				events.controller_changed();
				events.controller_changed();
			}
			must(!events.ready(), "no match samples or pacing across a platform event", trial, 0);
			sample.interrupted = events.resume();
			sample.timing.whole = 100;
			sample.timing.at += .1;
			must(trial.submit(sample, cap) == Graph::Decision::Reconcile && !trial.geometry.active() &&
					!trial.geometry.budget_stops && cap == 60 && events.ready() && !events.resume(),
					"one reset without penalizing the provider or changing the cap", trial, 0);
		}
	}
	submit(46);
	must(!burst.geometry.active() && burst.geometry.budget_stops == 1,
			"one large pacing spike ends a trial immediately", burst, 0);
	for (int i = 0; i < 15; ++i) submit(16);
	must(!burst.lighting.measuring(), "another slot cannot immediately follow the stall", burst, 0);
	for (int i = 0; i < 40; ++i) submit(16);
	must(burst.lighting.measuring(), "stable frames reopen the next eligible job", burst, 0);
	submit(16, 35);
	must(!burst.lighting.active() && burst.lighting.budget_stops == 1,
			"a delayed GPU spike also aborts the active trial", burst, 0);
}

void ground_choices() {
	using namespace adaptive;
	Graph graph;
	Graph::Input in{ { 0, 30, 2, 29 }, {}, 960, 540, 1, 60, 60, false, false };
	in.studio = true;
	in.ground = { {}, 650000, 110000 };
	int cap = 60;
	auto run = [&](Graph &g, int count, double ms, bool acknowledge = true) {
		for (int i = 0; i < count; ++i) {
			if (acknowledge) in.ground.applied = g.detail();
			in.timing.at += std::max(ms, 1000.0 / 60) / 1000;
			in.timing.whole = std::max(ms, 1000.0 / 60);
			in.timing.gpu = ms;
			g.submit(in, cap);
		}
	};
	Graph absent;
	in.ground = {};
	run(absent, 300, 28);
	must(absent.detail() == GroundDetail{}, "no landscape work in an empty view", absent, absent.adjustments);
	in.ground = { {}, 650000, 110000 };
	in.timing.at = 0;
	run(graph, 150, 30);
	must(graph.detail() == GroundDetail{ 1, false } && graph.testing_quality(), "grass can help at native 540p", graph, graph.adjustments);
	const auto first = in;
	Graph distant = graph;
	in.ground.grass_vertices = 0;
	in.ground.culled_grass = true;
	run(distant, 160, 15);
	must(distant.detail().grass == 1 && !distant.testing_quality(), "the reduced radius legitimately culls the last tile", distant, distant.adjustments);
	in.ground.culled_grass = false;
	run(distant, 1, 15);
	must(!distant.detail().grass, "explicitly removing grass releases the cut", distant, distant.adjustments);
	in = first;
	Graph refused = graph;
	in.ground.applied = {};
	run(refused, 60, 10, false);
	must(refused.detail() == GroundDetail{}, "a paused ground cannot claim a timing gain", refused, refused.adjustments);
	in = first;
	Graph ineffective = graph;
	run(ineffective, 50, 30);
	must(!ineffective.detail().grass, "undo an ineffective grass reduction", ineffective, ineffective.adjustments);
	in = first;
	run(graph, 85, 21);
	must(graph.detail() == GroundDetail{ 1, true }, "try the wave mesh separately", graph, graph.adjustments);
	run(graph, 125, 15);
	must(graph.detail() == GroundDetail{ 1, true } && !graph.testing_quality(), "preserve useful geometry savings", graph, graph.adjustments);
	Graph recovery = graph;
	const auto reduced = in;
	// The display may alternate short and long intervals even when there
	// is enough time for full detail. A slow mean or busy GPU still vetoes it.
	auto uneven = [&](double mean, double gpu) {
		Graph test = graph;
		auto view = reduced;
		int fps = 60;
		for (int i = 0; i < 960; ++i) {
			view.ground.applied = test.detail();
			const double interval = mean + (i % 2 ? 5.0 : -5.0);
			view.timing = { view.timing.at + interval / 1000, interval, 2, gpu };
			test.submit(view, fps);
		}
		return test.detail();
	};
	must(uneven(1000.0 / 60, 5) == GroundDetail{}, "paired display jitter permits recovery with measured headroom", graph, 0);
	must(uneven(17, 5) == graph.detail(), "12 and 22 ms frames average below 60 fps", graph, 0);
	must(uneven(20, 5) == graph.detail(), "sustained misses veto jitter recovery", graph, 0);
	must(uneven(1000.0 / 60, 0) == graph.detail(), "unknown GPU headroom cannot excuse jitter", graph, 0);
	must(uneven(1000.0 / 60, 13) == graph.detail(), "a busy GPU cannot excuse jitter", graph, 0);
	run(recovery, 1100, 3);
	must(recovery.detail() == GroundDetail{}, "return to the original meshes with headroom", recovery, recovery.adjustments);
	in = reduced;
	Graph paused = graph;
	in.owners.view = true;
	run(paused, 1, 23);
	must(paused.detail() == GroundDetail{}, "match gets original geometry", paused, paused.adjustments);
	in = reduced;
	++in.scene;
	run(graph, 1, 18);
	must(graph.detail() == GroundDetail{}, "a new scene starts at full detail", graph, graph.adjustments);
	GroundWork work{ { 2, true }, 62000, 21000 };
	work.include({ { 1, false }, 130000, 0 });
	must(work.grass_vertices == 192000 && !work.matches({ 1, true }) && !work.matches({ 2, true }),
			"all participating grounds must apply the change", graph, 0);
	work = { { 0, true }, 0, 21000 };
	work.include({ {}, 0, 18000 });
	must(work.wave_vertices == 39000 && !work.matches({}), "a stale wave reduction prevents full-detail acknowledgement", graph, 0);
	Graph stale;
	in.ground = work;
	run(stale, 360, 29, false);
	must(stale.adjustments > 1 && !stale.detail().coarse_water, "stale geometry cannot stall other trials", stale, stale.adjustments);
}

void match_sampling() {
	using namespace adaptive;
	using P = Passes;
	for (const uint32_t task : { P::SHADOW_LOD, P::SSR, P::SSIL, P::SSAO, P::FOG }) {
		Graph graph;
		Graph::Input in{ { 0, 22, 3, 22 }, {true, true, true}, 3456, 2234, 1, 60, 120, false, false };
		in.studio = in.share_layouts = true;
		in.passes.data = P::SAMPLING | P::SUN;
		in.match = { 7, 1000.0 / 60, 1, task };
		int cap = 60;
		auto run = [&](int n) {
			while (n--) {
				in.timing.at += in.timing.whole / 1000;
				graph.submit(in, cap);
			}
		};
		run(202);
		must(graph.requests() == task && graph.sampling_trial() && graph.lowest(SIZE, 1) == 1 &&
				graph.lowest(SHADOWS, 1) == 1 && graph.lowest(FAR, 0) == 0 && cap == 60,
				"only the delegated sampling stage can change", graph, 0);
		auto demand = in;
		const uint32_t both = task | (task << 16);
		must(graph.before_draw(0xffffffffu, in.match, true, false) == both &&
				!graph.before_draw(both, in.match, true, true) && !graph.before_draw(both, {}, true, false) &&
				!graph.before_draw(both, in.match, false, false), "a draw needs a current grant in both directions", graph, 0);
		++in.match.revision;
		must(!graph.before_draw(both, in.match, true, false), "drop previous requests before a settings change draws", graph, 0);
		run(1);
		must(!graph.requests() && !graph.testing_quality(), "settings cancel the pending measurement", graph, 0);
		for (int i = 0; i < 80 && !graph.sampling_trial(); ++i) run(1);
		must(graph.requests() == task, "measurement can restart", graph, 0);
		in.passes.data |= uint64_t(task) << 16;
		in.timing.whole = 16.67;
		in.timing.gpu = 15;
		run(120);
		must(graph.requests() == task && !graph.testing_quality(), "match retains proven relief", graph, 0);
		in.match.sampling = 0;
		must(!graph.before_draw(both, in.match, true, false), "manual sampling applies on the first draw", graph, 0);
		run(1);
		must(!graph.requests(), "manual setting revokes a proven change", graph, 0);
		in = demand;
		in.match.sampling = 0xffffffffu;
		in.passes.data = P::SUN;
		run(280);
		must(!graph.requests() && graph.lowest(SHADOWS, 1) == 1, "a grant cannot delegate the atlas", graph, 0);
		in.passes.data = task | (uint64_t(task) << 16) | (uint64_t(task) << 52);
		run(1);
		if (task & (P::SSR | P::SSAO | P::SSIL)) {
			must(graph.requests() == task, "start at the authored sampling rate", graph, 0);
		}
		in.match = {};
		run(1);
		must(!graph.requests(), "no stale sampling after handback", graph, 0);
		must(graph.before_draw(task, {}, false, false) == task, "standalone Studio retains its own task", graph, 0);
	}
}

void match_pacing() {
	using namespace adaptive;
	Graph graph;
	Graph::Input in{ { 0, 12, 3, 4 }, {true, true, true}, 1920, 1080, 1, 0, 120, false, false };
	in.studio = in.compare_geometry = in.share_layouts = true;
	in.passes.data = Passes::DEPTH;
	int cap = 0;
	auto run = [&](int count) {
		while (count--) {
			in.timing.at += 0.016;
			graph.submit(in, cap);
		}
	};
	in.match = { 7, 1000.0 / 45, 1 };
	run(200);
	must(graph.depth.measuring() && graph.rates.front() == in.match.target_ms && cap == 0 &&
			!graph.automatic_60 && !graph.requests(), "use the match budget without writing the display cap", graph, 0);
	++in.match.revision;
	run(1);
	must(!graph.depth.active() && graph.last == Graph::Decision::Reconcile,
			"an effect change invalidates a comparison in the same view", graph, 0);
	run(200);
	++in.match.owner;
	run(1);
	must(!graph.depth.active() && graph.last == Graph::Decision::Reconcile,
			"replacement at the same resolution and target receives a fresh window", graph, 0);
	in.max_fps = 30;
	run(1);
	must(graph.rates.front() == 1000.0 / 30 && cap == 30, "a lower device cap wins", graph, 0);
	in.max_fps = 0;
	in.screen_hz = 60; // startup display, before the match moved to 120 Hz
	in.match.target_ms = 1000.0 / 90;
	run(1);
	must(graph.rates.front() == in.match.target_ms && cap == 0, "explicit faster match target survives an unlimited cap", graph, 0);
	in.match.target_ms = NAN;
	run(1);
	must(!graph.match.owner && graph.rates.front() == 1000.0 / 60, "discard invalid match timing", graph, 0);
	in.match.target_ms = 1000.0 / 45;
	in.share_layouts = false;
	run(1);
	must(!graph.match.owner, "no match feed without project opt-in", graph, 0);
	in.share_layouts = true;
	run(1);
	in.match = {};
	run(1);
	must(!graph.match.owner && graph.rates.front() == 1000.0 / 60, "no renewed input releases the match budget", graph, 0);
	in.match = { 8, 1000.0 / 30, 1 };
	in.owners = {};
	run(1);
	must(!graph.match.owner && graph.automatic_60 && graph.rates.front() == 1000.0 / 60,
			"stale match cannot slow Studio after exit", graph, 0);
}

void draw_pacing() {
	adaptive::DrawPacing p;
	Steady s;
	for (int i = 0; i < 120; ++i) {
		const bool heavy = i % 2;
		const auto wait = p.delay(7, heavy ? 5100 : 2000, 16.67, 2, 6, 16.67);
		must(wait <= 5556 && (i < 60 || (heavy ? wait < 500 : wait >= 3100)), "pace variable script work within slack", s, 0);
	}
	must(!p.delay(7, 8500, 16.67, 2, 6, 16.67), "a late script never waits", s, 0);
	must(!p.delay(7, 10000 + 1000, 16.67, 2, 6, 16.67), "include a long physics tick before short scripts", s, 0);
	must(!p.delay(7, 1000, 16.67, 2, 15, 16.67), "leave a saturated GPU alone", s, 0);
	must(!p.delay(7, 1000, 16.67, 2, 6, 28), "a missed deadline never incurs a catch-up wait", s, 0);
	must(!p.delay(8, 1000, 16.67, 2, 6, 16.67), "new owner must measure again", s, 0);
	must(!p.delay(0, 1000, 16.67, 2, 6, 16.67), "a suspended owner cannot wait", s, 0);
}

void screen_providers() {
	using namespace adaptive;
	for (bool faster_transfer : { false, true }) {
		for (bool faster_metal : { false, true }) {
			Graph g;
			Graph::Input in{ { 0, 16.67, 3, 6 }, {}, 1920, 1080, 7, 60, 60, false, false };
			in.studio = in.compare_geometry = true;
			int cap = 60;
			auto tick = [&](bool refused = false) {
				in.timing.at += 0.01667;
				const bool native = g.metal_copy.alternate();
				const bool transfer = g.transfer.alternate();
				const auto actual = refused ? Passes::DECLINED | Passes::TRANSFER :
						native ? Passes::METAL : transfer ? Passes::TRANSFER : 0;
				in.passes.data = Passes::SCREEN | Passes::CAN_TRANSFER | Passes::CAN_METAL | actual;
				in.transfer_ms = transfer && faster_transfer ? 5 : 7;
				in.metal_copy_ms = native ? (faster_metal ? 4 : 7) : in.transfer_ms;
				g.submit(in, cap);
				must(!g.metal_copy.active() || g.transfer.settled(), "compare Metal only to a measured portable winner", g, 0);
			};
			for (int i = 0; i < 450; ++i) tick();
			must(g.transfer.alternate() == faster_transfer && g.metal_copy.alternate() == faster_metal &&
					g.metal_copy.comparisons == 1, "select the cheapest confirmed whole screen copy", g, 0);
			if (faster_metal) {
				tick(true);
				for (int i = 0; i < 400; ++i) tick();
				must(g.metal_blocked && !g.metal_copy.active() && g.transfer.alternate() == faster_transfer,
						"refused native copy returns to the proven portable path", g, 0);
			}
			in.interrupted = true;
			tick();
			in.interrupted = false;
			for (int i = 0; i < 390; ++i) tick();
			must(!g.transfer.active() && !g.metal_copy.active() && g.transfer.comparisons == 1,
					"quality revisions drop old winners without immediately repeating the same copy trials", g, 0);
			in.width = 2048;
			for (int i = 0; i < 450; ++i) tick();
			must(!g.metal_blocked && g.metal_copy.comparisons == 2 && g.transfer.comparisons == 2,
					"measure new attachments independently after a resize", g, 0);
			in.passes = {};
			in.timing.at += 0.01667;
			g.submit(in, cap);
			must(!g.transfer.active() && !g.transfer.settled() && !g.metal_copy.active(), "a missing reader cancels copy trials", g, 0);
		}
	}
}

void task_windows() {
	using namespace adaptive;
	Graph graph;
	Graph::Input in{ { 0, 16.67, 2, 6 }, {}, 1920, 1080, 1, 60, 60, false, false };
	in.studio = in.compare_geometry = in.compare_lighting = true;
	in.passes.data = Passes::DEPTH | Passes::SUBPASS | Passes::LISTS;
	int cap = 60;
	auto run = [&](int n) {
		while (n--) {
			in.timing.at += .01667;
			in.depth_ms = graph.depth.alternate() ? 4 : 6;
			in.post_ms = graph.post.alternate() ? 7 : 6;
			in.lighting_ms = 6;
			in.geometry_ms = 6;
			graph.submit(in, cap);
			int sampling = 0;
			for (auto *pass : graph.layouts()) sampling += pass->measuring();
			must(sampling <= 1, "one layout owns the GPU window", graph, 0);
		}
	};
	run(420);
	must(graph.depth.alternate() && graph.depth.comparisons == 1 && graph.post.comparisons == 1 &&
			!graph.post.alternate() && !graph.geometry.comparisons, "independent depth and post decisions on eligible passes only", graph, 0);
	in.passes.data = Passes::TILE;
	run(1);
	must(!graph.depth.active() && !graph.post.active(), "required depth or post immediately disallows a stale decision", graph, 0);
	in.owners = { true, true, true };
	run(280);
	must(!graph.geometry.comparisons, "external writer keeps layout control by default", graph, 0);
	in.share_layouts = true;
	run(280);
	must(graph.geometry.comparisons == 1 && graph.claimed.owns(SIZE) && !graph.requests() && cap == 60,
			"opted in game delegates equivalent layouts without surrendering its quality controls", graph, 0);
	in.passes.data = Passes::DEPTH;
	run(245);
	must(graph.depth.alternate(), "an eligible depth trial can run again", graph, 0);
	in.depth_ms = -1;
	in.timing.at += .01667;
	graph.submit(in, cap);
	must(!graph.depth.active(), "renderer refusal clears a depth winner", graph, 0);
}

void light_slices() {
	Steady state;
	path_light::LampEdits edits;
	must(edits.can_reuse(), "a new map has no stale direct samples", state, 0);
	std::vector<float> data(8 * 256);
	const float colour[] = { 1, 2, 3, 0 };
	for (int i = 254; i >= 0; i -= 2) edits.set(data, i, colour);
	must(!edits.flush([](size_t, size_t) { return false; }), "failed lamp upload stays dirty", state, 0);
	must(!edits.can_reuse(), "an uncommitted lamp edit blocks reuse", state, 0);
	must(edits.flush([](size_t start, size_t size) { return start == 4 && size == 254 * 8 + 4; }),
			"128 lamps in one range", state, 0);
	must(!edits.can_reuse(), "a probe-first upload cannot bless old wall lighting", state, 0);
	edits.swept(5, 7);
	must(!edits.can_reuse(), "near revisits do not complete a sweep", state, 0);
	edits.set(data, 1, colour);
	must(edits.flush([](size_t, size_t) { return true; }), "interleaved lamp update", state, 0);
	edits.swept(2, 7);
	must(!edits.can_reuse(), "another lamp edit restarts coverage", state, 0);
	edits.swept(6, 7);
	must(edits.can_reuse(), "one complete sweep restores reuse even across wrap", state, 0);
	edits.set(data, 8, colour);
	must(edits.flush([](size_t, size_t) { return false; }) && edits.uploads == 2 && edits.can_reuse() && data[28] == 0 && data[20] == 1,
			"unchanged lights and a second reader need no upload", state, 0);
	std::vector<uint32_t> near;
	const std::vector<uint32_t> pool{ 0, 1, 16, 4 };
	for (uint32_t count = 1; count <= 17; ++count) {
		for (uint32_t wanted = 0; wanted <= count; ++wanted) {
			uint32_t next = 0, first = 15;
			bool covered[17] = {};
			for (int frame = 0; frame < 17; ++frame) {
				path_light::select_near(pool, next, first, 17, count, wanted, near);
				must(near.size() <= wanted && near.size() < count, "near lighting leaves a sweep slot", state, 0);
				bool used[17] = {};
				for (uint32_t k = 0; k < count; ++k) {
					const auto i = k < near.size() ? near[k] : (first + k - near.size()) % 17;
					must(!used[i], "one writer per lightmap texel", state, 0);
					used[i] = covered[i] = true;
				}
				first = (first + count - near.size()) % 17;
			}
			for (bool seen : covered) must(seen, "whole map advances with a small visibility pool", state, 0);
		}
	}
	uint32_t next = 0;
	path_light::select_near(pool, next, 15, 17, 3, 2, near);
	must(near == std::vector<uint32_t>{ 1, 4 }, "prefer distinct visible texels outside a wrapped sweep", state, 0);
}

void throughput() {
	using namespace adaptive;
	Graph graph(Graph::Goal::Throughput);
	Graph::Input in{ { 0, 22, 3, 21 }, {}, 3840, 2160, 1, 0, 60, false, false };
	in.studio = in.compare_geometry = in.compare_lighting = true;
	in.passes.data = Passes::TILE | Passes::LISTS | Passes::OFFER_TILE;
	int observed = 0, changes = 0;
	auto run = [&](int n, double base) {
		while (n--) {
			const bool fused = graph.geometry.alternate();
			const bool lists = graph.lighting.alternate();
			constexpr uint64_t tile = (uint64_t(Passes::TILE) << 16) | (uint64_t(Passes::TILE) << 32);
			in.passes.data = (in.passes.data & ~tile) | (fused ? tile : 0);
			in.timing.whole = base * (lists ? 1.11 : fused ? 0.8 : 1.0);
			in.timing.at += in.timing.whole / 1000;
			in.timing.gpu = in.geometry_ms = in.lighting_ms = base * (lists ? 0.5 : fused ? 0.75 : 0.95);
			if (graph.submit(in, observed) == Graph::Decision::Reconcile) ++changes;
		}
	};
	run(390, 22);
	must(!graph.automatic_60 && !observed && changes == 1 && !graph.adjustments && !graph.requests(),
			"throughput owns no cap and leaves quality fixed without resetting the graph", graph, 0);
	must(graph.geometry.comparisons == 1 && graph.geometry.alternate() && graph.passes.offers_tile(),
			"compare split against a faster fused pass under persistent pressure", graph, 0);
	must(graph.lighting.comparisons == 1 && !graph.lighting.alternate(),
			"a faster GPU sample cannot hide slower uncapped frames", graph, 0);
	auto refused = graph;
	in.passes.data = Passes::TILE | Passes::LISTS | Passes::OFFER_TILE;
	in.timing.at += 0.02;
	refused.submit(in, observed);
	must(!refused.geometry.active(), "a missing fused draw revokes the tile grant", refused, 0);
	in.passes.data = Passes::TILE;
	run(1, 22);
	must(!graph.geometry.active(), "a reversed default invalidates the prior winner", graph, 0);
	++in.scene;
	in.passes.data = Passes::LISTS;
	run(120, 305);
	must(graph.lighting.comparisons == 2 && !graph.lighting.alternate(),
			"slow uncapped draws still compare providers without crediting slower output", graph, 0);
	++in.scene;
	in.timing.game_cpu_during_compile = 1;
	run(60, 305);
	must(!graph.lighting.measuring() && graph.lighting.comparisons == 2,
			"compilation is never a stable workload", graph, 0);
	in.timing.game_cpu_during_compile = 0;
	in.max_fps = 48;
	run(2, 22);
	must(observed == 48 && !graph.automatic_60 && graph.rates.size() == 1 && !graph.adjustments,
			"throughput respects a game cap", graph, 0);
	in.max_fps = 0;
	run(2, 22);
	must(!observed && !graph.automatic_60 && graph.rates.size() == 1 && !graph.adjustments,
			"releasing a game cap keeps throughput uncapped", graph, 0);
}

void effect_choices() {
	using namespace adaptive;
	using E = Graph::Effects;
	Graph graph(Graph::Goal::Throughput);
	Graph::Input in{ { 0, 13, 1, 10 }, {}, 1920, 1080, 1, 0, 60, false, false };
	in.studio = in.compare_geometry = in.compare_lighting = true;
	constexpr uint32_t jobs = E::ORDER | E::HISTORY | E::VOLUME_COPY | E::VOLUME_METAL | E::TRACE | E::INTEGRATE | E::ATLAS | E::NATIVE_SHADOW;
	int cap = 0;
	auto draw = [&](uint32_t refuse = 0) {
		auto &g = graph;
		const bool metal = g.fog_metal.alternate();
		const uint32_t used = (g.shadow_order.alternate() ? E::ORDER : 0u) |
				(g.reflection_history.alternate() ? E::HISTORY : 0u) |
				(g.trace.alternate() ? E::TRACE : 0u) | (g.integration.alternate() ? E::INTEGRATE : 0u) |
				(g.atlas.alternate() ? E::ATLAS : 0u) | (g.native_shadow.alternate() ? E::NATIVE_SHADOW : 0u) |
				(metal ? E::VOLUME_METAL : g.fog_transfer.alternate() ? E::VOLUME_COPY : 0u);
		in.effects.state = jobs | ((used & ~refuse) << 8) | (refuse << 16);
		in.timing.whole = 13 - int(g.shadow_order.alternate());
		in.timing.at += in.timing.whole / 1000;
		in.timing.gpu = 10 - int(g.reflection_history.alternate()) - (metal ? 2 : int(g.fog_transfer.alternate()));
		in.timing.gpu -= int(g.trace.alternate()) + int(g.integration.alternate()) + int(g.atlas.alternate());
		in.timing.gpu -= int(g.native_shadow.alternate());
		in.trace_ms = in.integration_ms = in.atlas_ms = in.shadow_ms = in.timing.gpu;
		in.order_ms = in.history_ms = in.volume_ms = in.metal_volume_ms = in.timing.gpu;
		g.submit(in, cap);
		int trials = 0;
		for (auto *p : g.layouts()) trials += p->measuring();
		must(trials <= 1, "effect providers serialize their timing windows", g, 0);
	};
	for (int n = 0; n < 820; ++n) draw();
	must(graph.trace.alternate() && graph.integration.alternate() && graph.atlas.alternate(),
			"trace, integration and atlas each win their own trial", graph, 0);
	must(graph.shadow_order.alternate() && graph.reflection_history.alternate() &&
			graph.fog_transfer.alternate() && graph.fog_metal.alternate(), "native effect winners and portable fog baseline", graph, 0);
	const auto settled = graph;
	const E mixed{ E::NATIVE_SHADOW | (E::NATIVE_SHADOW << 8), (uint64_t(99) << 32) | 1 };
	must(mixed.mixed() && mixed.direct() == 1 && mixed.fallback() == 99 && !mixed.refused(),
			"mixed shadow draws keep the provider eligible and expose both counts", graph, 0);
	must(graph.native_shadow.alternate() && graph.native_shadow.encoded > 0 &&
			std::string_view(graph.native_shadow.reason) == "faster_native_shadow", "shadow backend wins on the chosen layout", graph, 0);
	draw(E::NATIVE_SHADOW);
	must(!graph.native_shadow.active() && graph.atlas.alternate() && graph.blocked_effects == E::NATIVE_SHADOW,
			"native shadow refusal leaves the Vulkan atlas selected", graph, 0);
	graph = settled;
	draw(E::TRACE);
	must(!graph.trace.active() && graph.integration.alternate() && graph.atlas.alternate() &&
			graph.blocked_effects == E::TRACE, "tracing refusal keeps fog and raster", graph, 0);
	graph = settled;
	graph.fog_metal.reset(0);
	draw();
	must(graph.fog_metal.measuring(), "second volume trial started", graph, 0);
	draw(E::HISTORY);
	must(!graph.fog_metal.measuring() && graph.fog_transfer.alternate() && graph.shadow_order.alternate(),
			"another task's refusal aborts an active trial but preserves unrelated winners", graph, 0);
	graph = settled;
	graph.reflection_history.reset(0);
	draw();
	in.order_ms = -1;
	in.timing.at += .013;
	graph.submit(in, cap);
	must(!graph.reflection_history.measuring() && !graph.shadow_order.active(),
			"a lost order grant invalidates the concurrent history measurement", graph, 0);
	graph = settled;
	in.passes.data = uint64_t(Passes::FOG) << 16;
	draw();
	must(!graph.fog_transfer.settled() && !graph.fog_metal.active() && !graph.integration.active(), "a resized grid must qualify both paths again", graph, 0);
	graph = settled;
	in.passes.data = 0;
	draw(E::HISTORY | E::VOLUME_METAL);
	for (int n = 0; n < 400; ++n) draw();
	must(!graph.reflection_history.active() && !graph.fog_metal.active() && graph.fog_transfer.alternate() &&
			graph.blocked_effects == (E::HISTORY | E::VOLUME_METAL), "declines suppress only their own providers", graph, 0);
	in.width += 1;
	draw();
	must(!graph.blocked_effects && !graph.shadow_order.active(), "new size drops winners and refusals", graph, 0);
	in.effects = {};
	for (int n = 0; n < 350; ++n) {
		in.timing.at += .016;
		graph.submit(in, cap);
	}
	must(!graph.shadow_order.active() && !graph.reflection_history.active() &&
			!graph.fog_transfer.active() && !graph.fog_metal.active() &&
			!graph.integration.active() && !graph.trace.active() && !graph.atlas.active() && !graph.native_shadow.active(), "older kits never receive an effect grant", graph, 0);
}

void gather_choices() {
	using namespace adaptive;
	using E = Graph::Effects;
	Graph graph(Graph::Goal::Throughput);
	Graph::Input in{ { 0, 9, 1, 8 }, {}, 1920, 1080, 1, 0, 60, false, false };
	in.studio = in.compare_geometry = in.compare_lighting = true;
	int cap = 0;
	auto draw = [&](uint32_t jobs, uint32_t refuse = 0) {
		const uint64_t used = jobs & ~refuse & ((graph.ssil_gather.alternate() ? E::SSIL_GATHER : 0u) |
				(graph.ssao_gather.alternate() ? E::SSAO_GATHER : 0u) | (graph.sky.alternate() ? E::SKY : 0u));
		in.effects.state = jobs | (used << 8) | (uint64_t(refuse) << 16);
		const double cost = 8 - bool(used & E::SSIL_GATHER) + bool(used & E::SSAO_GATHER) - .2 * bool(used & E::SKY);
		in.ssil_ms = in.ssao_ms = in.sky_ms = in.timing.gpu = cost;
		in.timing.whole = cost + 1;
		in.timing.at += in.timing.whole / 1000;
		graph.submit(in, cap);
		must(!graph.ssil_gather.measuring() || !graph.ssao_gather.measuring(), "independent gather clocks", graph, 0);
	};
	constexpr uint32_t jobs = E::SSIL_GATHER | E::SSAO_GATHER | E::SKY;
	for (int i = 0; i < 650; ++i) draw(jobs);
	must(graph.ssil_gather.alternate() && graph.ssao_gather.settled() && !graph.ssao_gather.alternate() &&
			graph.effects.used(E::SSIL_GATHER) && !graph.effects.used(E::SSAO_GATHER) && graph.ssao_gather.encoded > 0,
			"keep only the profitable gather", graph, 0);
	must(graph.sky.alternate() && graph.effects.used(E::SKY), "keep the grouped sky independently", graph, 0);
	must(!graph.effects.used(255) && !graph.effects.offered(255) && !graph.effects.refused(),
			"extended receipts never alias legacy providers", graph, 0);
	const auto chosen = graph;
	draw(jobs, E::SSIL_GATHER);
	must(!graph.ssil_gather.active() && graph.blocked_effects == E::SSIL_GATHER && graph.ssao_gather.settled(),
			"refusal retires only the affected gather", graph, 0);
	graph = chosen;
	draw(E::SSAO_GATHER);
	must(!graph.ssil_gather.active() && graph.ssao_gather.settled(), "changed quality withdraws the fixed kernel", graph, 0);
	graph = chosen;
	in.passes.data = uint64_t(Passes::SSIL) << 16;
	draw(jobs);
	must(!graph.ssil_gather.active() && graph.ssao_gather.settled(), "new gather resolution invalidates the old winner", graph, 0);
	for (int i = 0; i < 650; ++i) draw(0);
	must(!graph.ssil_gather.active() && !graph.ssao_gather.active(), "old kit offers neither gather", graph, 0);
}

void confirm_layout() {
	using namespace adaptive;
	using Task = PassChoice::Task;
	Graph graph;
	for (int pass = 0; pass < 4; ++pass) {
		PassChoice p;
		p.task = pass == 3 ? Task::Sky : Task::Atlas;
		p.observe({ 1, 10, 3, 9 }, 16.67, 0, true);
		auto window = [&](int start, double gain, double noise) {
			for (int i = 0; i < 44; ++i) {
				const double saved = (p.alternate() ? gain : 0.0) + ((i % 11) % 3 - 1) * noise;
				p.observe({ 1.01 + (start + i) * .01, 10 - saved, 3, 9 - saved }, 16.67, 9 - saved, true);
			}
		};
		window(0, .12, .05);
		must(p.measuring() && !p.alternate() && !p.settled(), "a promising noisy pair needs clean confirmation", graph, 0);
		if (pass == 3) {
			p.observe({ 1.5, 10, 3, 9 }, 16.67, 9, false);
			must(!p.active() && !p.settled(), "withdrawal cancels the confirmation", graph, 0);
			continue;
		}
		window(44, pass == 2 ? -.2 : .12, pass == 1 ? .05 : 0);
		must(p.settled() && p.comparisons == 2 && p.alternate() == (pass == 0),
				"repeat only once and require the full margin again", graph, 0);
	}
}

void sky_confirmation() {
	using namespace adaptive;
	Graph graph;
	auto compare = [](double frame_jitter, double gpu_jitter, double last_gain = .12) {
		PassChoice p;
		p.task = PassChoice::Task::Sky;
		p.observe({ 1, 10, 3, 9 }, 16.67, 0, true);
		for (int window = 0; window < 8; ++window) {
			for (int i = 0; i < 11; ++i) {
				const double gain = p.alternate() ? (window == 6 ? last_gain : .12) : 0;
				// In each comparison one baseline tail is slightly higher.
				const bool peak = i == 8;
				const double base = peak && window % 4 == 3 ? .08 : 0;
				const bool jitter = peak && window % 4 == 1;
				const double frame = 10 - gain + (jitter ? frame_jitter : base);
				const double gpu = 9 - gain + (jitter ? gpu_jitter : base);
				p.observe({ 1.01 + (window * 11 + i) * .01, frame, 3, gpu }, 16.67, gpu, true);
			}
		}
		return p.settled() && p.alternate() && p.comparisons == 2;
	};
	must(compare(.14, .14), "confirmed sky gain survives jitter within the two baseline tails", graph, 0);
	must(!compare(.22, .14) && !compare(.14, .22), "either clock can reject a worse sky tail", graph, 0);
	must(!compare(.14, .14, .02) && !compare(.14, .14, -.12), "both orders must clear the sky margin again", graph, 0);
}

void provider_confirmation() {
	using namespace adaptive;
	using Task = PassChoice::Task;
	Graph graph;
	for (auto task : { Task::MetalCopy, Task::ReflectionHistory, Task::FogMetal, Task::Trace, Task::Integrate, Task::NativeShadow }) {
		for (int test = 0; test < 6; ++test) {
			PassChoice p;
			p.task = task;
			p.observe({ 1, 10, 3, 9 }, 16.67, 0, true);
			for (int window = 0; window < 8; ++window) {
				if (window == 4 && test == 4) {
					p.observe({ 1.45, 10, 3, 9 }, 16.67, -1, true);
					break;
				}
				for (int i = 0; i < 11; ++i) {
					const double gain = p.alternate() ? (test == 1 && window == 6 ? -.12 : .12) : 0;
					const bool gpu_only = test == 5 && window >= 4;
					const double gpu = 9 - (gpu_only ? 8 : 1) * gain;
					const double frame = 10 - (test == 2 || gpu_only ? 0 : gain) + (test == 3 && window == 5 && i == 8 ? .2 : 0);
					p.observe({ 1.01 + (window * 11 + i) * .01, frame, 3, gpu }, 16.67, gpu, true);
				}
				if (window == 3) must(!p.alternate() && p.measuring() == (test != 2),
						"only a small two-clock win starts independent confirmation", graph, 0);
			}
			must(p.alternate() == (test == 0) && (test || p.comparisons == 2),
					"require both orders, clocks and tails twice before a small native handoff", graph, 0);
		}
	}
}

void atlas_evidence() {
	using namespace adaptive;
	using Task = PassChoice::Task;
	Graph graph;
	auto compare = [&](Task task, double gpu_gain, double frame_gain, bool stall = false, bool reversed = false, bool noisy = false) {
		PassChoice p;
		p.task = task;
		p.observe({ 1, 10, 3, 9 }, 16.67, 0, true);
		for (int phase = 0; phase < 4; ++phase) {
			for (int i = 0; i < 11; ++i) {
				const double grant = p.alternate() ? (reversed && phase == 2 ? -1 : 1) : 0;
				const double gpu = 9 - grant * gpu_gain + (noisy ? ((i % 3) - 1) * .05 : 0.0);
				const double frame = 10 - grant * frame_gain + (stall && phase == 1 && i == 8 ? 1 : 0);
				p.observe({ 1.01 + (phase * 11 + i) * .01, frame, 3, gpu }, 16.67, gpu, true);
			}
		}
		must(p.comparisons == 1, "four complete atlas windows", graph, 0);
		return p.alternate();
	};
	must(compare(Task::Atlas, .12, .12), "small repeatable GPU and delivery saving", graph, 0);
	must(!compare(Task::Atlas, .02, .02) && !compare(Task::Atlas, .12, 0) && !compare(Task::Atlas, 0, .12),
			"noise or a saving on just one clock cannot change the atlas", graph, 0);
	must(!compare(Task::Atlas, .12, .12, true) && !compare(Task::Atlas, .12, .12, false, true),
			"reject slower tail frames and order-dependent atlas savings", graph, 0);
	must(!compare(Task::Atlas, .12, .12, false, false, true), "a gain smaller than three median deviations is noise", graph, 0);
	must(!compare(Task::NativeShadow, .12, .12), "a small atlas saving gives no credit to the native encoder", graph, 0);
}

void pass_choices() {
	using namespace adaptive;
	using P = Passes;
	Graph graph;
	Graph::Input in{ { 0, 16.67, 3, 6 }, {}, 1920, 1080, 1, 0, 120, false, false };
	in.studio = true;
	in.camera = 1;
	in.compare_geometry = in.compare_lighting = true;
	in.passes.data = P::LISTS | P::TILE | (uint64_t(2) << 48);
	int observed = 0;
	bool overlap = false;
	auto draw = [&]() {
		in.timing.at += in.timing.whole / 1000;
		in.geometry_ms = graph.geometry.alternate() ? 8 : 6;
		in.lighting_ms = graph.lighting.alternate() ? 4 : 6;
		graph.submit(in, observed);
		overlap |= graph.geometry.measuring() && graph.lighting.measuring();
		if (graph.automatic_60) in.max_fps = observed = 60;
	};
	for (int i = 0; i < 310; ++i) draw();
	must(graph.automatic_60 && graph.rates.size() == 1 && graph.rates[0] == 1000.0 / 60,
			"Studio defaults to a 60 FPS budget on a 120 Hz display", graph, 0);
	must(!overlap && graph.geometry.comparisons == 1 && graph.lighting.comparisons == 1 &&
			!graph.geometry.alternate() && graph.lighting.alternate(), "tile and list winners are measured independently", graph, 0);
	in.passes.data |= P::SSR;
	in.timing.whole = in.timing.gpu = 22;
	for (int i = 0; i < 52 && !graph.testing_quality(); ++i) draw();
	must(graph.requests() == P::SSR && graph.lighting.alternate(), "keep measured lighting constant during a reflection trial", graph, 0);
	in.timing.gpu = 6;
	in.timing.whole = 16.67;
	in.passes.data = 0;
	draw();
	must(!graph.lighting.active(), "a new cluster consumer revokes per-object lists", graph, 0);
	in.owners = { true, true, true };
	draw();
	must(!graph.automatic_60 && observed == 60, "a match can take over without rewriting the cap", graph, 0);
	in.owners = {};
	draw();
	must(graph.automatic_60, "an untouched automatic 60 resumes after handoff", graph, 0);
	in.owners = { true, true, true };
	draw();
	in.max_fps = 45;
	draw();
	in.owners = {};
	draw();
	must(!graph.automatic_60 && observed == 45, "a manual cap during handoff survives release", graph, 0);
	in.max_fps = 120;
	draw();
	must(!graph.automatic_60 && graph.rates.front() == 1000.0 / 120, "explicit 120 remains available", graph, 0);
	in.max_fps = 45;
	draw();
	must(!graph.automatic_60 && graph.rates.front() == 1000.0 / 45, "a lower manual cap wins", graph, 0);
	in.max_fps = 0;
	in.owners = { true, true, true };
	draw();
	must(!graph.automatic_60 && observed == 0, "no imposed cap on a game-owned view", graph, 0);
	in.owners = {};
	draw();
	must(graph.automatic_60 && observed == 60, "automatic pacing resumes on release", graph, 0);
	for (uint32_t flag : { P::SSR, P::SSIL, P::SSAO, P::SHADOW_LOD, P::FOG }) {
		Graph g;
		in.timing = { 0, 22, 2, 22 };
		in.max_fps = observed = 60;
		in.passes.data = flag;
		auto run = [&](int count) {
			for (int i = 0; i < count; ++i) {
				in.timing.at += in.timing.whole / 1000;
				g.submit(in, observed);
			}
		};
		run(202);
		must(g.requests() == flag && g.testing_quality() && g.lowest(SIZE, 1) == 1 && g.lowest(FAR, 0) == 0,
				"try only the available pass first", g, g.adjustments);
		Graph failed = g;
		const auto baseline = in;
		Graph refused = g;
		in.timing.gpu = 4;
		in.timing.whole = 16.67;
		for (int i = 0; i < 120 && refused.testing_quality(); ++i) {
			in.timing.at += 1.0 / 60;
			refused.submit(in, observed);
		}
		must(!refused.requests() && !refused.testing_quality(), "a faster frame without the requested pass never counts", refused, 0);
		in = baseline;
		in.passes.data |= uint64_t(flag) << 16;
		for (int i = 0; i < 120 && failed.testing_quality(); ++i) {
			in.timing.at += .022;
			failed.submit(in, observed);
		}
		must(!failed.requests() && !failed.testing_quality(), "an ineffective technique is reversed", failed, failed.adjustments);
		in = baseline;
		in.passes.data |= uint64_t(flag) << 16;
		in.timing.whole = 16.67;
		in.timing.gpu = 15;
		run(120);
		must(g.requests() == flag && !g.testing_quality(), "measured relief is retained", g, g.adjustments);
		Graph claimed = g;
		in.owners = { true, true, true };
		claimed.submit(in, observed);
		must(!claimed.requests(), "ownership revokes every view pass", claimed, 0);
		in.owners = {};
		in.timing.gpu = 4;
		run(400);
		must(!g.requests(), "recovered headroom restores authored quality", g, g.adjustments);
	}
	Graph defaults;
	in.passes.data = P::SSR | (uint64_t(P::SSR) << 16) | (uint64_t(P::SSR) << 52);
	defaults.submit(in, observed);
	must(defaults.requests() == P::SSR, "a half-size reflection starts at authored quality", defaults, 0);
	for (int i = 0; i < 400; ++i) {
		in.timing.at += 1.0 / 60;
		defaults.submit(in, observed);
	}
	must(defaults.requests() == (P::SSR << 16), "spare GPU time promotes a half-size pass", defaults, 0);
	in.owners.view = true;
	defaults.submit(in, observed);
	must(!defaults.requests(), "a match inherits its own sampling, including half size", defaults, 0);
}

int main() {
	effect_choices();
	light_slices();
	throughput();
	screen_providers();
	draw_pacing();
	match_sampling();
	match_pacing();
	task_windows();
	ground_choices();
	gather_choices();
	confirm_layout();
	sky_confirmation();
	atlas_evidence();
	provider_confirmation();
	pass_choices();
	geometry_choices();
	task_routing();
	studio_frames();
	adaptive_owners();
	resolution_steps();
	rate_owner();
	path_light_steps();
	const auto of = [](double ms, double worth) { return [=](const Steady &s) { return ms - each(s, worth); }; };
	{
		Machine m(120);
		m.run(60, of(4, 1), 2);
		must(m.changes == 0, "a light game is left alone", m.s, m.changes);
	}
	{
		Machine m(120);
		m.run(120, of(12, 1), 2);
		must(m.s.rate == 1 && m.down() == 0, "12 ms: 60 a second with all its looks, not 120 with fewer", m.s, m.changes);
		must(m.rate_changes <= 5, "and it does not go to and fro", m.s, m.rate_changes);
	}
	{
		Machine m(60);
		m.run(60, of(20, 1.5), 2);
		must(m.s.rate == 0 && m.down() >= 2 && m.down() <= 4, "20 ms: as few steps as 60 a second takes", m.s, m.changes);
		const int then = m.changes;
		m.run(300, of(20, 1.5), 2);
		must(m.changes - then <= 12, "and seldom tries for more", m.s, m.changes - then);
		m.run(120, of(6, 0.5), 2);
		must(m.down() == 0, "all back when it is light again", m.s, m.changes);
	}
	{
		Machine m(60);
		m.run(60, of(60, 1), 2);
		must(m.s.rate == 1, "60 ms: the slower rate, when all is down", m.s, m.changes);
	}
	{
		Machine m(60);
		m.run(40, of(5, 1), 25);
		must(!m.s.steps[0].down && !m.s.steps[2].down, "slow scripts: what only the graphics chip draws stays as it is", m.s, m.changes);
		must(m.s.rate == 1 && m.down() == 0, "nor what does not help them: 30 a second, all looks", m.s, m.changes);
	}
	{
		Machine m(60);
		m.run(1.5, of(20, 0), 2);
		must(m.down() > 0, "tried", m.s, m.changes);
		m.run(30, of(20, 0), 2);
		must(m.down() == 0, "what does not help is undone", m.s, m.changes);
	}
	{
		Machine m(120);
		m.s.hot = true;
		m.run(20, of(4, 1), 2);
		must(m.s.rate == 1 && m.down() == 0, "hot: 60 a second, all its looks", m.s, m.changes);
	}
	{
		Machine m(75);
		must(m.s.most_looks == 0, "75 Hz: not 37 before anything else", m.s, 0);
	}
	// First appearances: 60 ms drawing on three frames out of four for 4 seconds.
	for (double gpu : { 0.0, 4.0, 25.0 }) {
		Machine m(60);
		for (int i = 0; m.at < 14; i++) {
			const bool compiled = i % 4 != 0;
			const double draw = std::max(0.0, gpu - each(m.s, 2));
			const double whole = compiled ? 60 : std::max(1000.0 / 60, draw);
			m.at += whole / 1000;
			m.changes += m.s.frame({ m.at, whole, compiled ? 60.0 : 2.0, draw, compiled ? 2.0 : -1.0 });
		}
		if (gpu > 20) {
			must(m.changes > 0 && m.s.steps[0].down, "GPU stays over budget during compilation: reduce GPU work", m.s, m.changes);
		} else {
			must(m.changes == 0, "first appearances alone keep all looks and the display rate", m.s, m.changes);
		}
	}
	{
		Machine m(60);
		for (int i = 0; i < 40; ++i) {
			m.at += 0.060;
			m.changes += m.s.frame({ m.at, 60, 60, 4, 26 });
		}
		must(m.changes > 0 && !m.s.steps[0].down, "slow game logic still counts during compilation", m.s, m.changes);
	}
	{
		Machine m(120);
		m.s.hot = true;
		m.s.frame({ m.at, 60, 60, 4, 2 });
		must(m.s.rate == 1, "thermal pacing during compilation", m.s, 0);
	}
	{
		Machine m(60);
		m.run(60, of(20, 1.5), 2);
		for (int i = 0; i < 7200; ++i) {
			m.at += 1.0 / 60;
			m.changes += m.s.frame({ m.at, 1000.0 / 60, 5, 4, 2 });
		}
		must(m.down() == 0, "compilations finishing inside the frame budget still allow quality to recover", m.s, m.changes);
	}
	{
		Machine m(60);
		for (int i = 0; i < 100; ++i) {
			m.at += 0.040;
			m.changes += m.s.frame({ m.at, 40, 38, 0, 2 });
			if (i == 20) {
				must(m.changes == 0, "brief compilation burst with unknown GPU time is tolerated", m.s, m.changes);
			}
		}
		must(m.changes > 0, "continuous misses with unknown GPU time still act on measured submission work", m.s, m.changes);
	}
	return wrong;
}
