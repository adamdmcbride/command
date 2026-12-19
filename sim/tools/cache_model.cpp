// BAR native simulation tools. Follows Recoil's rules (GPL v2 or later).
//
// What a small processor's caches would make of a step: built in with
// -DBARSIM_CACHE_MODEL=ON the compiler calls here for every load and store of the
// simulation's own code (clang's -fsanitize-coverage=trace-loads,trace-stores), and
// two sets of caches are run along: a Cortex-A72's (32 KB 2 ways, 1 MB 16 ways) and
// a Cortex-A76's (64 KB 4 ways, 512 KB 8 ways, 2 MB 16 ways). No prefetcher, least
// recently used, the caches to itself; loads of the C library are not seen. Only
// inside Sim::Step. The report at exit: references and misses a step, for steps
// BARSIM_COUNTERS_FROM on.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <algorithm>
#include <string>
#include <unordered_map>
#include <vector>

#include <dlfcn.h>

namespace {

struct Cache {
	Cache(size_t bytes, size_t ways_) : ways(ways_), sets(bytes / 64 / ways_), tag(sets * ways_, ~0ull), used(sets * ways_, 0) {}
	size_t ways, sets;
	std::vector<uint64_t> tag, used;
	uint64_t clock = 0, misses = 0;
	bool Touch(uint64_t line) {
		const size_t at = size_t(line % sets) * ways;
		size_t oldest = at;
		++clock;
		for (size_t i = at; i < at + ways; ++i) {
			if (tag[i] == line) { used[i] = clock; return true; }
			if (used[i] < used[oldest]) oldest = i;
		}
		tag[oldest] = line;
		used[oldest] = clock;
		return false;
	}
};

struct Model {
	Cache a72l1{32u << 10, 2}, a72l2{1u << 20, 16}, a72l2q{256u << 10, 16};
	Cache a76l1{64u << 10, 4}, a76l2{512u << 10, 8}, a76l3{2u << 20, 16};
	uint64_t refs = 0, m[6] = {};
	bool on = false;
	long step = 0, from = 0, counted = 0;
	bool where = std::getenv("BARSIM_CACHE_PCS") != nullptr;        // the code that misses the 1 MB, by function
	std::unordered_map<const void*, uint64_t> pcs;
	void Line(uint64_t line, const void* pc) {
		++refs;
		if (!a72l1.Touch(line)) { ++m[0]; if (!a72l2.Touch(line)) { ++m[1]; if (where && step >= from) ++pcs[pc]; } if (!a72l2q.Touch(line)) ++m[2]; }
		if (!a76l1.Touch(line)) { ++m[3]; if (!a76l2.Touch(line)) { ++m[4]; if (!a76l3.Touch(line)) ++m[5]; } }
	}
	~Model() {
		if (counted == 0) return;
		const double n = double(counted);
		std::fprintf(stderr, "BARSIM_CACHE steps=%ld refs=%.0f a72_l1=%.0f a72_l2=%.0f a72_l2_quarter=%.0f a76_l1=%.0f a76_l2=%.0f a76_l3=%.0f (misses a step)\n", counted,
		             double(refs) / n, double(m[0]) / n, double(m[1]) / n, double(m[2]) / n, double(m[3]) / n, double(m[4]) / n, double(m[5]) / n);
		std::unordered_map<std::string, uint64_t> names;
		for (const auto& kv : pcs) {
			Dl_info info;
			names[(dladdr(kv.first, &info) != 0 && info.dli_sname != nullptr) ? info.dli_sname : "?"] += kv.second;
		}
		std::vector<std::pair<uint64_t, std::string>> top;
		for (const auto& kv : names) top.emplace_back(kv.second, kv.first);
		std::sort(top.rbegin(), top.rend());
		for (size_t i = 0; i < top.size() && i < 40; ++i) std::fprintf(stderr, "BARSIM_CACHE_PC %.0f %s\n", double(top[i].first) / n, top[i].second.c_str());
	}
};
Model& TheModel() { static Model model; return model; }
bool gOn = false;

inline void Access(const void* p, unsigned n, const void* pc) {
	if (!gOn) return;
	const uint64_t a = reinterpret_cast<uint64_t>(p);
	TheModel().Line(a >> 6, pc);
	if (((a + n - 1) >> 6) != (a >> 6)) TheModel().Line((a + n - 1) >> 6, pc);
}

}  // namespace

void CacheModelStep(bool begins) {
	Model& model = TheModel();
	if (begins) {
		static const long from = [] { const char* e = std::getenv("BARSIM_COUNTERS_FROM"); return e ? std::atol(e) : 0; }();
		model.from = from;
		if (model.step == from) { model.refs = 0; for (uint64_t& v : model.m) v = 0; }
		gOn = true;
	} else {
		gOn = false;
		if (++model.step > model.from) ++model.counted;
	}
}

extern "C" {
void __sanitizer_cov_load1(const void* p) { Access(p, 1, __builtin_return_address(0)); }
void __sanitizer_cov_load2(const void* p) { Access(p, 2, __builtin_return_address(0)); }
void __sanitizer_cov_load4(const void* p) { Access(p, 4, __builtin_return_address(0)); }
void __sanitizer_cov_load8(const void* p) { Access(p, 8, __builtin_return_address(0)); }
void __sanitizer_cov_load16(const void* p) { Access(p, 16, __builtin_return_address(0)); }
void __sanitizer_cov_store1(const void* p) { Access(p, 1, __builtin_return_address(0)); }
void __sanitizer_cov_store2(const void* p) { Access(p, 2, __builtin_return_address(0)); }
void __sanitizer_cov_store4(const void* p) { Access(p, 4, __builtin_return_address(0)); }
void __sanitizer_cov_store8(const void* p) { Access(p, 8, __builtin_return_address(0)); }
void __sanitizer_cov_store16(const void* p) { Access(p, 16, __builtin_return_address(0)); }
void __sanitizer_cov_trace_pc_guard(uint32_t*) {}
void __sanitizer_cov_trace_pc_guard_init(uint32_t*, uint32_t*) {}
}
