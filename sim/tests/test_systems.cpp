// BAR native simulation core (GPL v2 or later).
//
// The frame's systems (barsim/systems.h, slice NE-3): the list Sim::Step runs is the
// one written down in tests/data/systems.txt (order and declarations), and it keeps
// the rules a scheduler will rely on.
//
//   barsim_systems_tests sim/tests/data/systems.txt
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <string>

#include "barsim/sim.h"

using namespace barsim;

static int failures = 0;
#define CHECK(cond, ...)                                  \
	do {                                                  \
		if (!(cond)) {                                    \
			++failures;                                   \
			std::printf("FAIL %s:%d ", __FILE__, __LINE__); \
			std::printf(__VA_ARGS__);                     \
			std::printf("\n");                            \
		}                                                 \
	} while (0)

int main(int argc, char** argv) {
	std::set<std::string> names;
	for (size_t i = 0; i < Sim::SYSTEM_COUNT; ++i) {
		const SystemInfo& s = Sim::SystemAt(i);
		CHECK(s.name != nullptr && *s.name != '\0', "system %zu has no name", i);
		CHECK(names.insert(s.name).second, "system name %s twice", s.name);
		CHECK(s.recoil != nullptr && *s.recoil != '\0', "%s: no place in CGame::SimFrame", s.name);
		CHECK((s.reads & ~ALL_SECTIONS) == 0 && (s.writes & ~ALL_SECTIONS) == 0, "%s: a section that does not exist", s.name);
		CHECK(s.writes != 0, "%s: writes nothing", s.name);
		// rows: each row writes only its own, so no script and no draw from the one stream
		if (s.mode == SystemMode::Rows) {
			CHECK(!s.scripts && s.random == SystemRandom::None, "%s: rows with scripts or random numbers", s.name);
		}
	}
	// the first and the last are the call-ins that frame a frame
	CHECK(std::strcmp(Sim::SystemAt(1).name, "game-frame") == 0, "eventHandler.GameFrame is not first after the frame's start");
	CHECK(std::strcmp(Sim::SystemAt(Sim::SYSTEM_COUNT - 1).name, "game-frame-post") == 0, "eventHandler.GameFramePost is not last");

	if (argc > 1) {
		std::ifstream f(argv[1]);
		CHECK(f.is_open(), "cannot read %s", argv[1]);
		std::stringstream want;
		want << f.rdbuf();
		const std::string have = Sim::SystemsText();
		if (want.str() != have) {
			++failures;
			std::printf("FAIL the systems are not %s; now:\n%s", argv[1], have.c_str());
		}
	}
	if (failures == 0) {
		std::printf("BARSIM_SYSTEMS_TESTS_PASS systems=%zu\n", Sim::SYSTEM_COUNT);
		return 0;
	}
	std::printf("BARSIM_SYSTEMS_TESTS_FAIL %d\n", failures);
	return 1;
}
