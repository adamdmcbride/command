// Command Engine, Skirmish AI host (GPL v2 or later).
//
//   barsim_ai_host_tests HOST_EXECUTABLE FAKE_AI_LIBRARY
//
// The wire on its own; then a match with one unit and the fake AI
// (fake_ai.cpp) in its own process: events in, callbacks answered from the
// Sim, a move order and a resource share out as Recoil's network packets;
// then a library that does not load, which must end the host and not us.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "ai_host/ai_events.h"
#include "ai_host/ai_link.h"
#include "ai_host/wire.h"
#include "barsim/sim.h"

namespace {

int g_failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); ++g_failures; } } while (0)

void TestWire() {
	aih::Writer w;
	w.I32(-7); w.F32(1.5f); w.Bool(true); w.Str("abc"); w.Str(static_cast<const char*>(nullptr)); w.I16(-2);
	aih::Reader r(w.bytes.data(), w.bytes.size());
	CHECK(r.I32() == -7);
	CHECK(r.F32() == 1.5f);
	CHECK(r.Bool());
	CHECK(r.Str() == "abc");
	bool isNull = false;
	CHECK(r.Str(&isNull).empty() && isNull);
	CHECK(r.I16() == -2);
	CHECK(r.Ok() && r.AtEnd());
	CHECK(r.I32() == 0 && !r.Ok());   // past the end: fails, never reads beyond

	// an array the match filled in part: only the written part comes back,
	// the AI's own values after it stay
	aih::OutBuffer<int> out(5);
	out.Data()[0] = 4; out.Data()[1] = 0; out.Data()[2] = 9;
	aih::Writer w2;
	out.Send(w2);
	int mine[5] = {-1, -1, -1, -1, -1};
	aih::Reader r2(w2.bytes.data(), w2.bytes.size());
	r2.Into(mine, 5);
	CHECK(mine[0] == 4 && mine[1] == 0 && mine[2] == 9 && mine[3] == -1 && mine[4] == -1);

	// a bool that is not 0 or 1 does not read
	const uint8_t bad[1] = {7};
	aih::Reader r3(bad, 1);
	r3.Bool();
	CHECK(!r3.Ok());
}

const char* kDefs = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [
    {"name": "testbot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10, "allowRawMovement": true}
  ],
  "unitDefs": [
    {"id": 1, "name": "bot", "health": 300, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4,
     "turnInPlace": true, "turnInPlaceSpeedLimit": 1.0, "turnInPlaceAngleLimit": 90, "upright": true,
     "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300}
  ]
})";

void TestMatch(const std::string& host, const std::string& library) {
	barsim::Sim sim;
	barsim::DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(kDefs, error));
	CHECK(sim.Init(barsim::Map::Flat(64, 64, 5.0f), defs, error));
	CHECK(sim.AddTeam(0) && sim.AddTeam(1));
	CHECK(sim.SetTeamResource(0, "m", 3.0f));
	const int unit = sim.CreateUnit(1, 0, 200.0f, 200.0f, 0, &error);
	CHECK(unit >= 0);

	aih::AiLinkConfig cfg;
	cfg.hostExecutable = host;
	cfg.library = library;
	cfg.team = 0;
	cfg.skirmishAIId = 0;
	cfg.hostPlayer = 0;
	cfg.options["goal_x"] = "321";
	aih::AiLink link(sim, cfg);
	CHECK(link.Start());
	aih::AiEvents events(sim);
	events.Add(&link);

	events.UnitCreated(*sim.GetUnit(unit), -1);
	events.Update(0);
	CHECK(link.TakePackets().empty());
	events.Update(1);
	const std::vector<aih::AiNetPacket> packets = link.TakePackets();
	CHECK(packets.size() == 2);
	if (packets.size() == 2) {
		const aih::AiNetPacket& m = packets[0];
		CHECK(m.kind == aih::AiNetPacket::Kind::AiCommand);
		CHECK(m.unitId == unit && m.team == 0 && m.cmdId == 10 && m.aiCommandId == -1);
		CHECK(m.params.size() == 3 && m.params[0] == 321.0f && m.params[1] == 0.0f && m.params[2] == 100.0f);
		const aih::AiNetPacket& s = packets[1];
		CHECK(s.kind == aih::AiNetPacket::Kind::AiShare);
		CHECK(s.team == 0 && s.toTeam == 1 && s.metal == 3.0f && s.energy == 0.0f);   // capped to what the team has
	}
	// every entry the fake AI used is implemented: no stub was asked
	uint64_t stubCalls = 0;
	for (const uint64_t c : link.Stubs().Counts()) stubCalls += c;
	CHECK(stubCalls == 0);
	link.Stop(1);
	CHECK(!link.Running());
}

void TestBadLibrary(const std::string& host) {
	barsim::Sim sim;
	barsim::DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(kDefs, error));
	CHECK(sim.Init(barsim::Map::Flat(64, 64, 5.0f), defs, error));
	CHECK(sim.AddTeam(0));
	aih::AiLinkConfig cfg;
	cfg.hostExecutable = host;
	cfg.library = "/nonexistent/libSkirmishAI.dylib";
	aih::AiLink link(sim, cfg);
	CHECK(!link.Start());
	CHECK(!link.Running() && !link.Error().empty());
	aih::Writer w;
	w.I32(3);   // EVENT_UPDATE
	w.I32(5);
	CHECK(link.Deliver(w) == -1);   // a dead AI hears nothing; the match goes on
}

}  // namespace

int main(int argc, char** argv) {
	if (argc != 3) { std::fprintf(stderr, "usage: barsim_ai_host_tests HOST FAKE_AI_LIBRARY\n"); return 2; }
	TestWire();
	TestMatch(argv[1], argv[2]);
	TestBadLibrary(argv[1]);
	if (g_failures == 0) std::printf("ai_host tests: ok\n");
	return g_failures == 0 ? 0 : 1;
}
