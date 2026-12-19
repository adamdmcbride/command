// Command native simulation core (GPL v2 or later). See profile.h.
//
// The zones of profile.h as counters instead of Tracy's timeline
// (-DCOMMANDSIM_COUNTERS=ON): instructions and cycles of the thread per zone, the
// allocations in it, and a whole step's cost per frame. What the measuring
// itself costs is measured first and left out. Wall-clock time is not used: the
// numbers are the same on an idle and on a busy machine (cycles nearly).
//
//   COMMANDSIM_COUNTERS_OUT=file   where the report (JSON) goes at exit
//   COMMANDSIM_COUNTERS_FROM=n     leaves the first n frames out
//   COMMANDSIM_COUNTERS_TO=n       and those from n on
#include "commandsim/profile.h"

#ifdef COMMANDSIM_COUNTERS

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#if defined(__APPLE__)
#include <pthread.h>
extern "C" int thread_selfcounts(int type, void* buf, size_t n);
extern "C" void (*malloc_logger)(uint32_t type, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t result, uint32_t skip);
#elif defined(__linux__)
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace commandsim {
namespace {

struct Counts { uint64_t ins = 0, cyc = 0; };

Counts Read() {
	Counts c;
#if defined(__APPLE__)
	thread_selfcounts(1, &c, sizeof c);
#elif defined(__linux__)
	static const int fds[2] = {
		[] { perf_event_attr a{}; a.type = PERF_TYPE_HARDWARE; a.size = sizeof a; a.config = PERF_COUNT_HW_INSTRUCTIONS; a.exclude_kernel = 1; return int(syscall(SYS_perf_event_open, &a, 0, -1, -1, 0)); }(),
		[] { perf_event_attr a{}; a.type = PERF_TYPE_HARDWARE; a.size = sizeof a; a.config = PERF_COUNT_HW_CPU_CYCLES; a.exclude_kernel = 1; return int(syscall(SYS_perf_event_open, &a, 0, -1, -1, 0)); }()};
	if (fds[0] >= 0) { if (read(fds[0], &c.ins, 8) != 8) c.ins = 0; }
	if (fds[1] >= 0) { if (read(fds[1], &c.cyc, 8) != 8) c.cyc = 0; }
#endif
	return c;
}

bool measured = false;
#if defined(__APPLE__)
pthread_t measuredThread;                // the thread the zones are read on (no thread_local: it allocates)
#endif
std::atomic<uint64_t> allocations{0};
#if defined(__APPLE__)
void OnMalloc(uint32_t type, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uint32_t) {
	if ((type & 2u) != 0 && pthread_equal(pthread_self(), measuredThread)) allocations.fetch_add(1, std::memory_order_relaxed);
}
#endif

struct Node {
	std::string name;
	int parent = -1;
	std::map<std::string, int> children;
	uint64_t calls = 0, ins = 0, cyc = 0, allocs = 0;   // exclusive
};

struct State {
	std::vector<Node> nodes{Node{"(outside)", -1, {}, 0, 0, 0, 0}};
	std::vector<int> open;
	Counts last;
	uint64_t lastAllocs = 0;
	uint64_t boundaryIns = 0, boundaryCyc = 0;
	long frame = -1, from = 0, to = 1L << 40;
	std::vector<std::pair<uint64_t, uint64_t>> frames;  // a step's instructions and cycles
	uint64_t stepIns = 0, stepCyc = 0;
	bool ready = false;

	bool Counting() const { return frame >= from && frame < to; }
	int Top() const { return open.empty() ? 0 : open.back(); }

	void Charge(const Counts& now) {
		const uint64_t ins = now.ins - last.ins, cyc = now.cyc - last.cyc;
		const uint64_t i = ins > boundaryIns ? ins - boundaryIns : 0, c = cyc > boundaryCyc ? cyc - boundaryCyc : 0;
		const uint64_t a = allocations.load(std::memory_order_relaxed);
		if (Counting()) {
			Node& n = nodes[size_t(Top())];
			n.ins += i; n.cyc += c; n.allocs += a - lastAllocs;
		}
		if (!open.empty() && nodes[size_t(open[0])].name == "Sim::Step") { stepIns += i; stepCyc += c; }
	}
	void Resume() {
		lastAllocs = allocations.load(std::memory_order_relaxed);
		last = Read();
	}
	void Begin(const char* name, size_t length) {
		const Counts now = Read();
		Init();
		Charge(now);
		const std::string key(name, length);
		const int top = Top();
		auto it = nodes[size_t(top)].children.find(key);
		int id;
		if (it == nodes[size_t(top)].children.end()) {
			id = int(nodes.size());
			nodes.push_back(Node{key, top, {}, 0, 0, 0, 0});
			nodes[size_t(top)].children[key] = id;
		} else id = it->second;
		if (Counting()) nodes[size_t(id)].calls++;
		open.push_back(id);
		Resume();
	}
	void End() {
		const Counts now = Read();
		if (open.empty()) return;
		Charge(now);
		open.pop_back();
		Resume();
	}
	void Init() {
		if (ready) return;
		ready = true;
		measured = true;
		if (const char* e = std::getenv("COMMANDSIM_COUNTERS_FROM")) from = std::atol(e);
		if (const char* e = std::getenv("COMMANDSIM_COUNTERS_TO")) to = std::atol(e);
#if defined(__APPLE__)
		measuredThread = pthread_self();
		malloc_logger = OnMalloc;
#endif
		// what two readings in a row see of themselves
		uint64_t bestI = ~0ull, bestC = ~0ull;
		for (int i = 0; i < 2000; ++i) {
			const Counts a = Read(), b = Read();
			bestI = std::min(bestI, b.ins - a.ins);
			bestC = std::min(bestC, b.cyc - a.cyc);
		}
		boundaryIns = bestI; boundaryCyc = bestC;
		last = Read();
	}
	void Frame() {
		Init();
		if (Counting()) frames.emplace_back(stepIns, stepCyc);
		stepIns = stepCyc = 0;
		++frame;
	}
	uint64_t Sum(int id, uint64_t Node::*member) const {
		uint64_t s = nodes[size_t(id)].*member;
		for (const auto& c : nodes[size_t(id)].children) s += Sum(c.second, member);
		return s;
	}
	void Report(std::FILE* out, int id, int depth) const {
		const Node& n = nodes[size_t(id)];
		std::fprintf(out, "%s{\"zone\":\"", depth ? ",\n" : "");
		for (const char ch : n.name) std::fputc((ch == '"' || ch == '\\' || static_cast<unsigned char>(ch) < 32) ? '_' : ch, out);
		std::fprintf(out, "\",\"depth\":%d,\"calls\":%llu,\"ins\":%llu,\"cyc\":%llu,\"self_ins\":%llu,\"self_cyc\":%llu,\"allocs\":%llu}", depth,
		             static_cast<unsigned long long>(n.calls), static_cast<unsigned long long>(Sum(id, &Node::ins)), static_cast<unsigned long long>(Sum(id, &Node::cyc)),
		             static_cast<unsigned long long>(n.ins), static_cast<unsigned long long>(n.cyc), static_cast<unsigned long long>(Sum(id, &Node::allocs)));
		for (const auto& c : n.children) Report(out, c.second, depth + 1);
	}
	~State() {
		if (!measured) return;
		if (Counting() && stepIns > 0) frames.emplace_back(stepIns, stepCyc);
		const char* path = std::getenv("COMMANDSIM_COUNTERS_OUT");
		std::FILE* out = path != nullptr ? std::fopen(path, "w") : nullptr;
		if (out == nullptr) return;
		std::fprintf(out, "{\"frames\":[");
		for (size_t i = 0; i < frames.size(); ++i) std::fprintf(out, "%s[%llu,%llu]", i ? "," : "", static_cast<unsigned long long>(frames[i].first), static_cast<unsigned long long>(frames[i].second));
		std::fprintf(out, "],\n\"zones\":[");
		Report(out, 0, 0);
		std::fprintf(out, "]}\n");
		std::fclose(out);
	}
};

thread_local State state;

}  // namespace

void ProfileZoneBegin(const char* name, size_t length) { state.Begin(name, length); }
void ProfileZoneEnd() { state.End(); }
size_t ProfileDepth() { return state.open.size(); }
void ProfileUnwind(size_t depth) { while (state.open.size() > depth) state.End(); }
void ProfileMessage(const char*, size_t) {}
void ProfileFrame() { state.Frame(); }

}  // namespace commandsim

#endif
