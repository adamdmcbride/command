// The dispatcher (include/dispatcher.h, docs/DISPATCHER.md). C++ and not Rust: it sits beside graphics
// drivers and game engines, which are C++, and both programs that use it link C++ already.
#include "dispatcher.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace {

using std::map;
using std::set;
using std::string;
using std::vector;

// ---- the rule's numbers ----
constexpr double kPicture = 1.5;        // points of 100 that are a better picture for certain
constexpr double kEqual = 0.75;         // points that nobody sees
constexpr double kMs = 0.10;            // the least time worth changing for
constexpr double kMsPart = 0.05;        // ... and the least part of ours
constexpr double kNoise = 2.0;          // times the noise, for both
constexpr double kReserve = 0.12;      // of the frame that stays free
constexpr double kIdle = 0.25;          // what time on a part that waits anyway counts
constexpr int kRounds = 3;              // samples that make a measurement
// ---- and play's (in frames) ----
constexpr int kWindow = 120;            // frames that are looked at
constexpr int kSettle = 180;            // after a switch, before the next
constexpr int kBack = 600;              // of room before a job goes back
constexpr int kPatience = 300;          // late for so long: then something that is seen a little may go
constexpr int kBounce = 1800;           // sooner than this is bouncing: the wait doubles
constexpr int kMostBack = kBack * 8;

const char *const kPlaces[] = {"gpu", "gpu_compute", "gpu_rays", "gpu_neural", "neural_engine", "cpu", "cpu_slow", "gpu2"};
const char *const kPlaceNames[] = {"the graphics chip", "the graphics chip's compute queue", "the graphics chip's ray units",
	"the graphics chip's neural units", "the neural engine", "the processor's fast cores", "the processor's efficient cores", "the second graphics card"};

string place_name(const string &place) {
	for (int i = 0; i < 8; i++) {
		if (place == kPlaces[i]) return kPlaceNames[i];
	}
	return "";
}

bool on_cpu(const string &place) { return place == "cpu" || place == "cpu_slow"; }
// Those that share one queue, so that jobs on them wait for each other.
string queue_of(const string &place) { return place == "gpu_rays" || place == "gpu_neural" ? "gpu" : place; }

string fmt(const char *f, ...) {
	char b[1024];
	va_list a;
	va_start(a, f);
	vsnprintf(b, sizeof b, f, a);
	va_end(a);
	return b;
}

vector<string> split(const string &s, char by) {
	vector<string> out;
	size_t at = 0;
	while (at <= s.size()) {
		size_t end = s.find(by, at);
		if (end == string::npos) end = s.size();
		if (end > at) out.push_back(s.substr(at, end - at));
		at = end + 1;
	}
	return out;
}

string join(const vector<string> &v, const string &by) {
	string out;
	for (const string &s : v) out += (out.empty() ? "" : by) + s;
	return out;
}

// ---- a line: words, then name=value and flags, "quotes" round what has spaces ----
struct Line {
	vector<string> words;               // those without "=", the verb first
	map<string, string> named;
	bool flag(const string &name) const { return std::find(words.begin(), words.end(), name) != words.end(); }
	string text(const string &name, const string &none = "") const {
		auto i = named.find(name);
		return i == named.end() ? none : i->second;
	}
	double number(const string &name, double none = 0.0) const {
		auto i = named.find(name);
		if (i == named.end()) return none;
		double v = atof(i->second.c_str());
		return std::isfinite(v) ? v : none;
	}
	vector<string> list(const string &name) const { return split(text(name), ','); }
	string word(size_t i) const { return i < words.size() ? words[i] : ""; }
};

Line parse(const string &s) {
	Line line;
	size_t i = 0;
	while (i < s.size()) {
		while (i < s.size() && isspace((unsigned char)s[i])) i++;
		if (i >= s.size() || s[i] == '#') break;
		string token, name;
		bool quoted = false, named = false;
		for (; i < s.size() && (quoted || !isspace((unsigned char)s[i])); i++) {
			if (s[i] == '"') quoted = !quoted;
			else if (s[i] == '=' && !quoted && !named) { named = true; name = token; token.clear(); }
			else token += s[i];
		}
		if (named) line.named[name] = token;
		else line.words.push_back(token);
	}
	return line;
}

string quote(string s) {
	for (char &c : s) if (c == '"' || c == '\n' || c == '\r') c = '\'';
	return "\"" + s + "\"";
}

struct Sample { double gpu = 0, cpu = 0, noise = 0, score = -1, score_noise = 0; int delay = 0; bool moving = false; };

// What an implementation did here: the middle of its samples, and how far they wander.
struct Measure {
	vector<Sample> samples;
	bool whole = false;                 // given as one finished measurement
	bool ready() const { return whole || (int)samples.size() >= kRounds; }
	static double middle(vector<double> v) {
		std::sort(v.begin(), v.end());
		return v.size() % 2 ? v[v.size() / 2] : 0.5 * (v[v.size() / 2 - 1] + v[v.size() / 2]);
	}
	template <class F> static double half_spread(const vector<Sample> &s, F f) {
		double lo = f(s[0]), hi = lo;
		for (const Sample &x : s) { lo = std::min(lo, f(x)); hi = std::max(hi, f(x)); }
		return 0.5 * (hi - lo);
	}
	Sample result() const {
		Sample r;
		if (samples.empty()) return r;
		vector<double> g, c, q;
		r.moving = true;
		for (const Sample &s : samples) {
			g.push_back(s.gpu); c.push_back(s.cpu); q.push_back(s.score);
			r.delay = std::max(r.delay, s.delay);
			r.moving = r.moving && s.moving;
			r.noise = std::max(r.noise, s.noise);
			r.score_noise = std::max(r.score_noise, s.score_noise);
		}
		r.gpu = middle(g); r.cpu = middle(c); r.score = middle(q);
		r.noise = std::max(r.noise, half_spread(samples, [](const Sample &s) { return s.gpu + s.cpu; }));
		r.score_noise = std::max(r.score_noise, half_spread(samples, [](const Sample &s) { return s.score; }));
		return r;
	}
};

struct Impl {
	string key, title, api, place = "gpu";
	vector<string> jobs, needs;
	bool ours = false, temporal = false;
};

struct Job {
	string key, title, first, when = "frame", unseen = "menu";
	double budget = 0;                  // ms; 0: none
	double least = 0;                   // the least picture
	double matter = 1;                  // how much its picture counts beside the other jobs'; 0: never lowered
	int lag = 0;                        // frames it may come late
	vector<string> after;
	string today;                       // what the program draws it with now
	// decided:
	string ours, would, draws, why;
	bool waits = false;                 // another would be taken, but the owner has not seen it
	bool still = false;                 // never moved in play
	string lowered_from;                // in play: what it goes back to
};

struct Verdict { bool wins = false; string why; };

}  // namespace

struct Dispatcher {
	string machine = "unknown", api;
	set<string> has;
	vector<string> job_order;
	map<string, Job> jobs;
	vector<Impl> impls;
	map<string, Measure> measures;      // "job impl"; a fused one "job+job impl"
	map<string, string> failed;         // "job impl" -> why
	map<string, Sample> pictures;       // "job impl" -> its score, that came with the program
	map<string, double> handoffs;       // "api place" ... see handoff()
	set<string> approved, trying;
	vector<string> log;
	string busy = "nothing";            // "gpu", "cpu": the part that holds the frame up
	double target = 0;                  // frames a second the player chose; 0: none
	double rest_gpu = 0, rest_cpu = 0;  // ms of a frame that are in no job
	bool skipping = false;              // kept lines of another machine
	bool decided = false;
	string answer;
	// play:
	vector<float> cpu, gpu;
	int frame = 0, settled_at = 0, room = 0, back_after = kBack, returned_at = -kBounce;
	int late_since = 0;                 // the last frame that was in time
	string sw_job, sw_to, sw_why;
	bool sw_back = false;

	// ---- looking up ----
	const Impl *impl(const string &job, const string &key) const {
		for (const Impl &i : impls) {
			if (i.key == key && std::find(i.jobs.begin(), i.jobs.end(), job) != i.jobs.end()) return &i;
		}
		return nullptr;
	}

	void note(const string &s) {
		if (std::find(log.begin(), log.end(), s) == log.end()) log.push_back(s);
	}

	// What the data's way to this implementation and back costs, ms; -1: never measured. Nothing where it works
	// on the drawing interface's own textures.
	double handoff(const Impl &i) const {
		double sum = 0;
		if (!i.api.empty() && i.api != api) {
			auto f = handoffs.find(i.api);
			if (f == handoffs.end()) return -1;
			sum += f->second;
		}
		if (i.place == "gpu2" || i.place == "neural_engine") {
			auto f = handoffs.find(i.place);
			if (f == handoffs.end()) return -1;
			sum += f->second;
		}
		return sum;
	}

	// "" where it can do its job here, else why not.
	string why_not(const string &job, const Impl &i) const {
		for (const string &n : i.needs) if (!has.count(n)) return "needs " + n + ", which this machine has not";
		if (i.place == "gpu2" && !has.count("gpu2")) return "there is no second graphics card";
		if (i.place == "neural_engine" && !has.count("neural_engine")) return "there is no neural engine";
		auto f = failed.find(job + " " + i.key);
		if (f != failed.end()) return "failed here (" + f->second + "); not tried again until something changes";
		return "";
	}

	bool measured(const string &job, const string &key, Sample *out = nullptr) const {
		auto m = measures.find(job + " " + key);
		if (m == measures.end() || !m->second.ready()) return false;
		if (out) *out = m->second.result();
		return true;
	}

	// Time that counts: that of the part which holds the frame up in full, the other's a little.
	double cost(const Sample &s, double move, bool to_cpu) const {
		double g = s.gpu + (to_cpu ? 0 : move), c = s.cpu + (to_cpu ? move : 0);
		if (busy == "gpu") return g + kIdle * c;
		if (busy == "cpu") return c + kIdle * g;
		return g + c;
	}

	static double both(double a, double b) { return std::sqrt(a * a + b * b); }

	// Whether `a` beats `b` (which holds the job), both measured: a clearly better picture within the time, or the
	// same picture clearly cheaper. Anything else stays with `b`.
	Verdict beats(const Sample &a, double ca, const Sample &b, double cb, double budget) const {
		double dq = a.score - b.score, dt = ca - cb;
		double qn = kNoise * both(a.score_noise, b.score_noise), tn = kNoise * both(a.noise, b.noise);
		double qm = std::max(kPicture, qn), tm = std::max({kMs, kMsPart * cb, tn});
		string sizes = fmt("picture %+.1f, time %+.2f ms", dq, dt);
		if (dq > qm) {
			if (budget > 0 && ca > budget) return {false, sizes + fmt(": a better picture, but over its %.1f ms", budget)};
			return {true, sizes + fmt(": a clearly better picture (by more than %.1f)", qm)};
		}
		if (dq < -kEqual) return {false, sizes + ": a worse picture"};
		if (dt >= -tm) return {false, sizes + fmt(": a tie (a better picture by %.1f, or %.2f ms less, would win)", qm, tm)};
		if (qn > kPicture) return {false, sizes + ": cheaper, but the picture's score wanders too much to call it the same"};
		return {true, sizes + fmt(": the same picture, clearly cheaper (by more than %.2f ms)", tm)};
	}

	// `i` against what holds the job.
	Verdict against(const Job &job, const Impl &i, const Impl &holder) const {
		string no = why_not(job.key, i);
		if (!no.empty()) return {false, no};
		Sample a, b;
		if (!measured(job.key, i.key, &a)) return {false, "not measured here yet"};
		if (!measured(job.key, holder.key, &b)) return {false, "ours is not measured here yet"};
		if (i.temporal && !a.moving) return {false, "it looks at earlier frames, and no moving picture of it was scored"};
		if (a.delay > job.lag) return {false, fmt("it comes %d frames late; this job may be %d", a.delay, job.lag)};
		if (a.score < job.least) return {false, "its picture is below the least"};
		double move = handoff(i), held = handoff(holder);
		if (move < 0) return {false, "what handing over to " + (i.api.empty() ? i.place : i.api) + " costs was never measured"};
		Verdict v = beats(a, cost(a, move, on_cpu(i.place)), b, cost(b, std::max(0.0, held), on_cpu(holder.place)), job.budget);
		if (move > 0) v.why += fmt(" (%.2f ms of it handing over)", move);
		return v;
	}

	// ---- deciding ----
	const Impl *ours_of(const Job &job) const {
		const Impl *first = impl(job.key, job.first);
		if (first && first->ours && why_not(job.key, *first).empty()) return first;
		for (const Impl &i : impls) {
			if (i.ours && i.jobs.size() == 1 && i.jobs[0] == job.key && why_not(job.key, i).empty()) return &i;
		}
		return nullptr;
	}

	void decide() {
		decided = true;
		for (const string &k : job_order) {
			Job &job = jobs[k];
			const Impl *base = ours_of(job), *best = base;
			job.ours = base ? base->key : "";
			job.why = base ? "ours; nothing beats it here" : "nothing here can do it";
			for (int pass = 0; base && pass < 2; pass++) {       // (ours first: the others must beat the best of ours)
				for (const Impl &i : impls) {
					if (&i == base || i.ours == (pass == 1) || i.jobs.size() != 1 || i.jobs[0] != k) continue;
					if (!against(job, i, *base).wins) continue;
					Verdict v = against(job, i, *best);
					if (best == base || v.wins) { best = &i; job.why = v.why; }
				}
			}
			job.would = best ? best->key : "";
		}
		fused();
		hold();
		for (const string &k : job_order) settle(jobs[k]);
	}

	// The most picture that holds the player's frame rate: while the chosen ones take too long, the one whose
	// picture loses least for the time it gives is replaced. A processor that is late with its own work is not
	// helped by a worse picture, so then nothing is lowered for it.
	void hold() {
		if (target <= 0) return;
		const double limit = 1000.0 / target * (1 - kReserve);
		for (int step = 0; step < 64; step++) {
			double g = rest_gpu, c = rest_cpu;
			for (const string &k : job_order) {
				const Impl *i = impl(k, jobs[k].would);
				Sample s;
				if (!i || jobs[k].when == "start" || i->jobs[0] != k || !measured(join(i->jobs, "+"), i->key, &s)) continue;
				g += s.gpu + (on_cpu(i->place) ? 0 : std::max(0.0, handoff(*i)));
				c += s.cpu + (on_cpu(i->place) ? std::max(0.0, handoff(*i)) : 0);
			}
			if (g <= limit && c <= limit) return;
			const bool gpu_late = g - limit >= c - limit;
			Job *take = nullptr;
			const Impl *to = nullptr;
			double least = 0, saved_by = 0, lost_by = 0;
			for (const string &k : job_order) {
				Job &job = jobs[k];
				const Impl *now = impl(k, job.would);
				Sample a, b;
				if (job.matter <= 0 || job.when == "start" || !now || now->jobs.size() > 1 || !measured(k, now->key, &b)) continue;
				for (const Impl &i : impls) {
					if (&i == now || i.jobs.size() != 1 || i.jobs[0] != k || !why_not(k, i).empty() || !measured(k, i.key, &a)) continue;
					double mi = handoff(i), mn = std::max(0.0, handoff(*now));
					if (mi < 0 || a.delay > job.lag || (i.temporal && !a.moving) || a.score < job.least) continue;
					auto side = [&](const Sample &s, const Impl &x, double m, bool gpu) { return (gpu ? s.gpu : s.cpu) + (on_cpu(x.place) != gpu ? m : 0); };
					double saved = side(b, *now, mn, gpu_late) - side(a, i, mi, gpu_late);
					// (what it adds to the other part must fit there)
					double other = side(a, i, mi, !gpu_late) - side(b, *now, mn, !gpu_late);
					if (saved <= std::max(kMs, kNoise * both(a.noise, b.noise)) || (gpu_late ? c : g) + other > std::max(limit, gpu_late ? c : g)) continue;
					double lost = std::max(0.0, b.score - a.score) * job.matter, rate = lost / saved;
					if (take && rate >= least) continue;
					take = &job; to = &i; least = rate; saved_by = saved; lost_by = lost;
				}
			}
			if (!take) {
				note(gpu_late ? fmt("%.0f frames a second are out of reach here: the graphics chip needs %.1f ms of %.1f, and nothing is left to lower", target, g, limit)
							  : fmt("the processor is the slow part (%.1f ms of %.1f); a worse picture would not help, so it is left alone", c, limit));
				return;
			}
			take->would = to->key;
			take->why = fmt("to hold %.0f frames a second: %.2f ms less, %.1f points of picture", target, saved_by, -lost_by);
		}
	}

	// One implementation of several jobs against the best separate ones, measured together.
	void fused() {
		for (const Impl &i : impls) {
			if (i.jobs.size() < 2) continue;
			string pair, name;
			bool can = true;
			double budget = 0, move = 0;
			for (const string &k : i.jobs) {
				auto j = jobs.find(k);
				if (j == jobs.end() || j->second.would.empty() || !why_not(k, i).empty()) { can = false; break; }
				const Impl *w = impl(k, j->second.would);
				if (!w || w->jobs.size() > 1) { can = false; break; }
				pair += (pair.empty() ? "" : "+") + j->second.would;
				budget += j->second.budget;
				move += std::max(0.0, handoff(*w));
			}
			if (!can) continue;
			name = join(i.jobs, "+");
			Sample a, b;
			double own = handoff(i);
			if (!measured(name, i.key, &a) || !measured(name, pair, &b)) {
				note(name + ": " + i.key + " does all of it, but has not been measured against " + pair);
				continue;
			}
			if (own < 0 || (i.temporal && !a.moving)) continue;
			Verdict v = beats(a, cost(a, own, false), b, cost(b, move, false), budget);
			if (!v.wins) { note(name + ": " + i.key + " against " + pair + ": " + v.why); continue; }
			for (const string &k : i.jobs) { jobs[k].would = i.key; jobs[k].why = "does " + name + " in one: " + v.why; }
		}
	}

	// What it draws with: today's, until the owner has seen the other.
	void settle(Job &job) {
		const Impl *today = job.today.empty() ? nullptr : impl(job.key, job.today);
		string now = today && why_not(job.key, *today).empty() ? job.today : job.ours;
		if (!job.today.empty() && now != job.today)
			note(job.key + ": " + job.today + " is out: " + (today ? why_not(job.key, *today) : "there is no such thing"));
		job.waits = !job.today.empty() && job.would != now && !approved.count(job.key + " " + job.would);
		if (job.waits) note(job.key + ": the measurement takes " + job.would + " where the program draws with " + now + "; it waits for the owner to see pictures");
		job.draws = job.waits ? now : job.would;
		job.lowered_from.clear();
	}

	// ---- play: a cheaper implementation of the same picture while the frame is late, and back ----
	static double p90(vector<float> v) {
		if (v.empty()) return 0;
		std::sort(v.begin(), v.end());
		return v[(v.size() * 9) / 10 < v.size() ? (v.size() * 9) / 10 : v.size() - 1];
	}

	int tick(float c, float g, float target, bool can_switch) {
		if (!std::isfinite(c) || !std::isfinite(g) || target <= 0) return 0;
		frame++;
		if ((int)cpu.size() < kWindow) { cpu.push_back(c); gpu.push_back(g); }
		else { cpu[frame % kWindow] = c; gpu[frame % kWindow] = g; }
		if ((int)cpu.size() < kWindow || frame % 15) return !sw_job.empty() && can_switch ? 1 : 0;
		double pc = p90(cpu), pg = p90(gpu), worst = std::max(pc, pg);
		busy = worst < 0.9 * target ? "nothing" : pg >= pc ? "gpu" : "cpu";
		if (frame - settled_at < kSettle) return 0;
		if (worst <= target) late_since = frame;
		// one that waits to be taken is taken, unless what it was for has passed
		if (!sw_job.empty() && sw_back == (worst > target)) sw_job.clear();
		if (!sw_job.empty()) return can_switch ? 1 : 0;
		if (worst > target) {
			room = 0;
			lower();
		} else {
			raise(target, pc, pg);
		}
		return !sw_job.empty() && can_switch ? 1 : 0;
	}

	// The frame rate was asked for, so a way that the owner has not picked may stand in while it is late, and goes
	// back. First one of the same picture; after kPatience frames of being late, the one that loses least per ms.
	void lower() {
		const bool gpu_late = busy != "cpu";
		const bool worse = frame - late_since >= kPatience;
		double best = 0;
		bool best_same = false;
		for (const string &k : job_order) {
			Job &job = jobs[k];
			const Impl *now = impl(k, job.draws);
			Sample a, b;
			if (!now || job.still || now->jobs.size() > 1 || !measured(k, now->key, &b)) continue;
			for (const Impl &i : impls) {
				if (&i == now || i.jobs.size() != 1 || i.jobs[0] != k || !why_not(k, i).empty() || !measured(k, i.key, &a)) continue;
				double move = handoff(i), was = std::max(0.0, handoff(*now));
				if (move < 0 || a.delay > job.lag || (i.temporal && !a.moving)) continue;
				const bool same = a.score >= b.score - kEqual && kNoise * both(a.score_noise, b.score_noise) <= kPicture;
				if (!same && (!worse || job.matter <= 0 || a.score < job.least)) continue;
				auto side = [&](const Sample &x, const Impl &of, double m) { return (gpu_late ? x.gpu : x.cpu) + (on_cpu(of.place) != gpu_late ? m : 0); };
				double saved = side(b, *now, was) - side(a, i, move);
				if (saved <= std::max(kMs, kNoise * both(a.noise, b.noise))) continue;
				double lost = same ? 0 : std::max(0.0, b.score - a.score) * job.matter;
				double worth = same ? saved : saved / std::max(lost, 0.01);
				if (best > 0 && ((best_same && !same) || (best_same == same && worth <= best))) continue;
				best = worth; best_same = same;
				sw_job = k; sw_to = i.key; sw_back = false;
				sw_why = fmt("the frame is late and %s is the slow part: %.2f ms less, %s", gpu_late ? "the graphics chip" : "the processor", saved, same ? "the same picture" : fmt("%.1f points of picture", b.score - a.score).c_str());
			}
		}
	}

	void raise(double target, double pc, double pg) {
		for (const string &k : job_order) {
			Job &job = jobs[k];
			if (job.lowered_from.empty()) continue;
			Sample a, b;
			const Impl *up = impl(k, job.lowered_from);
			if (!up || !measured(k, up->key, &a) || !measured(k, job.draws, &b)) continue;
			if (pg + std::max(0.0, a.gpu - b.gpu) > 0.85 * target || pc + std::max(0.0, a.cpu - b.cpu) > 0.85 * target) { room = 0; return; }
			room += 15;
			if (room < back_after) return;
			sw_job = k; sw_to = job.lowered_from; sw_back = true; sw_why = "there is room again";
			return;
		}
	}

	string take_switch() {
		if (sw_job.empty()) return "none";
		Job &job = jobs[sw_job];
		const Impl *from = impl(sw_job, job.draws), *to = impl(sw_job, sw_to);
		bool history = (from && from->temporal) || (to && to->temporal);
		string line = "switch " + sw_job + " from=" + job.draws + " to=" + sw_to + (history ? " reset_history" : "") + " why=" + quote(sw_why);
		if (sw_back) { job.lowered_from.clear(); returned_at = frame; }
		else {
			if (frame - returned_at < kBounce) back_after = std::min(back_after * 2, kMostBack);
			if (job.lowered_from.empty()) job.lowered_from = job.draws;
		}
		job.draws = sw_to;
		log.push_back(line);
		if (log.size() > 200) log.erase(log.begin(), log.begin() + 100);
		settled_at = frame; room = 0;
		cpu.clear(); gpu.clear();
		sw_job.clear();
		return line;
	}

	// ---- measuring: what to try next, unseen ----
	string trial(const string &where) const {
		if (where != "menu" && where != "loading") return "none why=\"only in a menu or while loading\"";
		// ours and each other in turn, a round at a time, so that what else the machine does falls on all alike
		for (int round = 0; round < kRounds; round++) {
			for (const string &k : job_order) {
				const Job &job = jobs.at(k);
				if (job.unseen == "never" || (job.unseen == "loading" && where != "loading") || job.when == "start") continue;
				int others = 0;
				for (const Impl &i : impls) others += i.jobs.size() == 1 && i.jobs[0] == k && why_not(k, i).empty();
				if (others < 2) continue;
				for (const Impl &i : impls) {
					if (i.jobs.size() != 1 || i.jobs[0] != k || !why_not(k, i).empty()) continue;
					auto m = measures.find(k + " " + i.key);
					if (m != measures.end() && (m->second.whole || (int)m->second.samples.size() > round)) continue;
					return "trial " + k + " " + i.key + fmt(" round=%d", round + 1);
				}
			}
		}
		return "none why=\"everything that works here is measured\"";
	}

	// ---- the frame: what runs when, on which part ----
	struct Slot { string job, impl, place; double from, to; };

	vector<Slot> frame_order(string *error = nullptr) const {
		vector<Slot> out;
		map<string, double> free_at, done;
		set<string> left;
		for (const string &k : job_order) if (jobs.at(k).when != "start" && !jobs.at(k).draws.empty()) left.insert(k);
		set<string> fused_done;
		while (!left.empty()) {
			bool moved = false;
			for (const string &k : job_order) {
				if (!left.count(k)) continue;
				const Job &job = jobs.at(k);
				const Impl *i = impl(k, job.draws);
				// (a fused one waits for what all of its jobs wait for)
				vector<string> waits;
				for (const string &o : i && i->jobs.size() > 1 ? i->jobs : vector<string>{k}) {
					auto j = jobs.find(o);
					if (j != jobs.end()) for (const string &a : j->second.after)
						if (!i || std::find(i->jobs.begin(), i->jobs.end(), a) == i->jobs.end()) waits.push_back(a);
				}
				if (std::any_of(waits.begin(), waits.end(), [&](const string &a) { return left.count(a) > 0; })) continue;
				left.erase(k);
				moved = true;
				if (i && i->jobs.size() > 1) {
					if (fused_done.count(i->key)) { done[k] = done[i->jobs[0]]; continue; }
					fused_done.insert(i->key);
				}
				double at = 0;
				for (const string &a : waits) if (done.count(a)) at = std::max(at, done[a]);
				Sample s;
				string name = i && i->jobs.size() > 1 ? join(i->jobs, "+") : k;
				measured(name, job.draws, &s);
				string place = i ? i->place : "gpu";
				// (the processor has many cores: its jobs do not wait for each other; a queue of the graphics chip does)
				if (!on_cpu(place)) at = std::max(at, free_at[queue_of(place)]);
				double length = std::max(0.0, on_cpu(place) ? std::max(s.cpu, s.gpu) : s.gpu + s.cpu) + (i ? std::max(0.0, handoff(*i)) : 0);
				out.push_back({name, job.draws, place, at, at + length});
				free_at[queue_of(place)] = std::max(free_at[queue_of(place)], at + length);
				for (const string &o : i && i->jobs.size() > 1 ? i->jobs : vector<string>{k}) done[o] = at + length;
			}
			if (!moved) {
				if (error) *error = "these wait for each other: " + join(vector<string>(left.begin(), left.end()), ", ");
				break;
			}
		}
		return out;
	}

	string frame_text() const {
		string error, out;
		vector<Slot> slots = frame_order(&error);
		set<string> machines;
		for (const Slot &s : slots) {
			const Impl *i = nullptr;
			for (const string &k : split(s.job, '+')) if (!i) i = impl(k, s.impl);
			vector<string> beside;
			for (const Slot &o : slots) if (&o != &s && o.from < s.to - 1e-9 && s.from < o.to - 1e-9) beside.push_back(o.job);
			out += fmt("  %6.2f to %6.2f ms  %-16s %-18s on %s", s.from, s.to, s.job.c_str(), s.impl.c_str(), place_name(s.place).c_str());
			if (i && !i->api.empty() && i->api != api) out += ", through " + i->api + fmt(" (%.2f ms to hand over)", std::max(0.0, handoff(*i)));
			if (!beside.empty()) out += ", beside " + join(beside, ", ");
			out += "\n";
		}
		if (!error.empty()) out += "  error: " + error + "\n";
		return out;
	}

	// ---- what it says ----
	string row(const Job &job, const Impl &i) const {
		Sample s;
		string name = i.jobs.size() > 1 ? join(i.jobs, "+") : job.key;
		bool known = measured(name, i.key, &s);
		string numbers = known ? fmt("%6.2f ms +-%.2f  picture %5.1f +-%.1f", s.gpu + s.cpu, s.noise, s.score, s.score_noise) : string("      not measured            ");
		string word;
		if (i.key == job.draws) word = "draws it now";
		else if (i.key == job.ours) word = "ours, and the one to beat";
		else if (i.jobs.size() > 1) word = why_not(job.key, i).empty() ? "does " + name + " in one" : why_not(job.key, i);
		else if (const Impl *holder = impl(job.key, job.ours)) word = against(job, i, *holder).why;
		return fmt("    %-7s %-18s %s  ", i.ours ? "ours" : "theirs", i.key.c_str(), numbers.c_str()) + word + "\n";
	}

	// The jobs that something not ours does, or would do, and by how much it won: what ours has to get better at.
	string handed_off() const {
		string out;
		for (const string &k : job_order) {
			const Job &job = jobs.at(k);
			const Impl *would = impl(k, job.would), *draws = impl(k, job.draws);
			if (would && !would->ours) out += "handed " + k + " " + job.would + (job.would == job.draws ? "" : " not_drawn") + " instead_of=" + job.ours + " why=" + quote(job.why) + "\n";
			else if (draws && !draws->ours) out += "handed " + k + " " + job.draws + " instead_of=" + job.ours + " why=\"today's, not for a measurement\"\n";
		}
		return out;
	}

	string report(const string &only = "") const {
		string out;
		if (only.empty()) {
			out += "Machine: " + machine + (api.empty() ? "" : ", drawing with " + api) + "\n";
			out += "Slow part now: " + (busy == "gpu" ? string("the graphics chip") : busy == "cpu" ? "the processor" : "nothing is late") + "\n";
			if (target > 0) out += fmt("Holding: %.0f frames a second, %.1f ms each\n", target, 1000.0 / target);
			out += "\n";
		}
		for (const string &k : job_order) {
			if (!only.empty() && only != k) continue;
			const Job &job = jobs.at(k);
			const Impl *i = impl(k, job.draws);
			out += job.title + " (" + k + "): drawn by " + (job.draws.empty() ? "nothing" : job.draws) + (i ? i->ours ? ", ours, on " : ", theirs, on " : "") + (i ? place_name(i->place) : "") + "\n";
			if (job.would != job.draws && job.lowered_from.empty()) out += "    the measurement would take " + job.would + " (" + job.why + "); today's stays until the owner sees pictures\n";
			else if (!job.lowered_from.empty()) out += "    moved from " + job.lowered_from + " while the frame is late\n";
			else out += "    why: " + job.why + "\n";
			for (int pass = 0; pass < 2; pass++)
				for (const Impl &r : impls)
					if (r.ours == (pass == 0) && std::find(r.jobs.begin(), r.jobs.end(), k) != r.jobs.end()) out += row(job, r);
		}
		if (only.empty()) {
			out += "\nOne frame (each job's own measured time; the engine's own drawing is not in it):\n" + frame_text();
			string handed = handed_off();
			out += "\nHanded off (what ours has to get better at):\n" + (handed.empty() ? "  nothing\n" : handed);
			if (!log.empty()) out += "\nNoted:\n";
			for (const string &l : log) out += "  " + l + "\n";
		}
		return out;
	}

	// ---- keeping ----
	string keep() const {
		string out = "kept " + quote(machine) + "\n";
		for (const auto &[key, m] : measures)
			for (const Sample &s : m.samples)
				out += (m.whole ? "measure " : "sample ") + key + fmt(" gpu=%.4f cpu=%.4f noise=%.4f score=%.3f score_noise=%.3f delay=%d", s.gpu, s.cpu, s.noise, s.score, s.score_noise, s.delay) + (s.moving ? " moving" : "") + "\n";
		for (const auto &[key, why] : failed) out += "fail " + key + " why=" + quote(why) + "\n";
		for (const string &t : trying) out += "died " + t + "\n";
		for (const auto &[what, ms] : handoffs) out += "handoff " + what + fmt(" %.4f\n", ms);
		out += "kept end\n";
		for (const string &a : approved) out += "approve " + a + "\n";
		return out;
	}

	// ---- the words ----
	string say(const Line &l) {
		const string verb = l.word(0), a = l.word(1), b = l.word(2);
		// (kept lines of another machine, driver or version: measured anew. What the owner approved stays.)
		if (verb == "kept") { skipping = a != "end" && a != machine; return skipping ? "changed: measured anew\n" : ""; }
		if (skipping && verb != "approve") return "";
		if (verb == "machine") {
			string key = l.text("key", a);
			if (key != machine) { measures.clear(); failed.clear(); trying.clear(); handoffs.clear(); log.clear(); busy = "nothing"; }
			machine = key;
			api = l.text("api");
			vector<string> h = l.list("has");
			has = set<string>(h.begin(), h.end());
			return "";
		}
		// not to be moved in play
		if (verb == "still") {
			auto j = jobs.find(a);
			if (j == jobs.end()) return "error: there is no job " + a + "\n";
			j->second.still = true;
			return "";
		}
		if (verb == "job") {
			if (a.empty()) return "error: job needs a name\n";
			string when = l.text("when", "frame"), unseen = l.text("unseen", "menu");
			if (when != "frame" && when != "lag" && when != "background" && when != "start") return "error: when=" + when + "\n";
			if (unseen != "menu" && unseen != "loading" && unseen != "never") return "error: unseen=" + unseen + "\n";
			if (!jobs.count(a)) job_order.push_back(a);
			Job j;
			j.key = a; j.title = l.text("title", a); j.first = l.text("default"); j.when = when; j.unseen = unseen;
			j.matter = l.number("matter", 1);
			j.budget = l.number("budget"); j.least = l.number("least"); j.after = l.list("after");
			j.lag = when == "frame" ? 0 : (int)l.number("lag", when == "background" ? 1e6 : 0);
			jobs[a] = j;
			decided = false;
			return "";
		}
		if (verb == "impl") {
			Impl i;
			i.key = a; i.title = l.text("title", a); i.jobs = l.list("for"); i.api = l.text("api"); i.place = l.text("place", "gpu");
			i.needs = l.list("needs"); i.ours = l.flag("ours"); i.temporal = l.flag("temporal");
			if (a.empty() || i.jobs.empty()) return "error: impl needs a name and for=JOB\n";
			if (place_name(i.place).empty()) return "error: there is no place " + i.place + "\n";
			for (const string &k : i.jobs) if (!jobs.count(k)) return "error: there is no job " + k + "\n";
			impls.erase(std::remove_if(impls.begin(), impls.end(), [&](const Impl &o) { return o.key == a && o.jobs == i.jobs; }), impls.end());
			impls.push_back(i);
			decided = false;
			return "";
		}
		if (verb == "today" || verb == "approve" || verb == "unapprove" || verb == "start" || verb == "ran" || verb == "died" || verb == "fail" || verb == "measure" || verb == "sample") {
			if (a.empty() || b.empty()) return "error: " + verb + " needs a job and an implementation\n";
			const string key = a + " " + b;
			if (verb == "approve") approved.insert(key);
			else if (verb == "unapprove") approved.erase(key);
			else if (verb == "ran") trying.erase(key);
			else if (verb == "died") failed[key] = "the program ended while it was tried";
			else if (verb == "measure" || verb == "sample") {
				for (const string &k : split(a, '+')) if (!jobs.count(k)) return "error: there is no job " + k + "\n";
				Sample s;
				s.gpu = std::max(0.0, l.number("gpu")); s.cpu = std::max(0.0, l.number("cpu")); s.noise = std::fabs(l.number("noise"));
				s.score = l.number("score", -1); s.score_noise = std::fabs(l.number("score_noise")); s.delay = (int)l.number("delay"); s.moving = l.flag("moving");
				auto known = pictures.find(key);
				if (!l.named.count("score") && known != pictures.end()) { s.score = known->second.score; s.score_noise = known->second.score_noise; s.moving = known->second.moving; }
				else if (!l.named.count("score")) return "error: " + key + " has no score= and no picture line\n";
				if (!(l.named.count("gpu") || l.named.count("cpu"))) return "error: " + verb + " needs gpu= or cpu=\n";
				Measure &m = measures[key];
				if (verb == "measure") { m.samples = {s}; m.whole = true; }
				else if (!m.whole) { m.samples.push_back(s); if (m.samples.size() > 9) m.samples.erase(m.samples.begin()); }
			} else {
				auto j = jobs.find(a);
				const Impl *i = impl(a, b);
				if (j == jobs.end() || !i) return "error: " + a + " has no " + b + "\n";
				if (verb == "today") j->second.today = b;
				// (the one that works everywhere is never marked: there is nothing under it)
				else if (verb == "start") { if (b != j->second.first) trying.insert(key); }
				else {
					trying.erase(key);
					failed[key] = l.text("why", "it failed");
					note(a + ": " + b + " failed (" + failed[key] + ")");
					if (sw_job == a) sw_job.clear();
					if (decided) decide();
				}
			}
			return "";
		}
		// what it looks like, scored where the program was made (the same everywhere): for samples that only have times
		if (verb == "picture") {
			if (a.empty() || b.empty() || !l.named.count("score")) return "error: picture needs a job, an implementation and score=\n";
			Sample &p = pictures[a + " " + b];
			p.score = l.number("score", -1); p.score_noise = std::fabs(l.number("score_noise"));
			p.moving = l.flag("moving");
			return "";
		}
		if (verb == "handoff") {
			if (a.empty() || b.empty()) return "error: handoff needs a name and ms\n";
			handoffs[a] = std::max(0.0, atof(b.c_str()));
			return "";
		}
		if (verb == "target") { target = std::max(0.0, atof(a.c_str())); return ""; }
		if (verb == "rest") { rest_gpu = std::max(0.0, l.number("gpu")); rest_cpu = std::max(0.0, l.number("cpu")); return ""; }
		if (verb == "busy") { busy = a; return ""; }
		if (verb == "decide") {
			string out;
			for (const string &k : job_order) {
				bool safe = false;
				for (const Impl &i : impls) safe = safe || (i.ours && i.needs.empty() && i.jobs.size() == 1 && i.jobs[0] == k && i.place != "gpu2" && i.place != "neural_engine" && i.api.empty());
				if (!safe) out += "error: " + k + " has nothing of ours that works everywhere\n";
			}
			decide();
			for (const string &k : job_order) out += "use " + k + " " + (jobs[k].draws.empty() ? "none" : jobs[k].draws) + "\n";
			return out;
		}
		if (verb == "handoffs") { if (!decided) decide(); return handed_off(); }
		if (verb == "report") { if (!decided) decide(); return report(a); }
		if (verb == "frame") { if (!decided) decide(); return frame_text(); }
		if (verb == "switch") return take_switch() + "\n";
		if (verb == "trial") return trial(a) + "\n";
		if (verb == "works") {
			const Impl *i = impl(a, b);
			string no = i ? why_not(a, *i) : "there is no such thing";
			return (no.empty() ? "yes" : "no why=" + quote(no)) + "\n";
		}
		if (verb == "keep") return keep();
		return "error: " + verb + " is not a word here\n";
	}
};

extern "C" {

Dispatcher *dispatcher_new(void) { return new Dispatcher; }
void dispatcher_free(Dispatcher *d) { delete d; }

const char *dispatcher_say(Dispatcher *d, const char *lines) {
	if (!d) return "error: no dispatcher\n";
	string in = lines ? lines : "", out;
	for (const string &s : split(in, '\n')) {
		Line l = parse(s);
		if (!l.words.empty()) out += d->say(l);
	}
	d->skipping = false;
	d->answer = out;
	return d->answer.c_str();
}

int dispatcher_frame(Dispatcher *d, float cpu_ms, float gpu_ms, float target_ms, int can_switch) {
	return d ? d->tick(cpu_ms, gpu_ms, target_ms, can_switch != 0) : 0;
}

}
