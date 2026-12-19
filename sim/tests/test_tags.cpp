// BAR native simulation core.
//
// Unit tags and tag expressions (WP-PA-15, core/src/unit_tags.cpp):
//   1. the grammar and its errors;
//   2. a pack's unit shows up in the right factories, by its tags, and is built;
//      target and transport tags;
//   3. the equivalence check over exported data (each directory given): with
//      BAR's data, which declares no tags, every unit's build list is the
//      named one in the same order, every weapon's category masks are as
//      loaded, nothing gains a category bit, and the tag reader given each
//      list as "a | b | ..." matches the same units as the names and masks.
// Run: build/barsim_tags_tests [data dir...]  (each with defs.json and combat_defs.json)
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "barsim/sim.h"

using namespace barsim;

namespace {
int gChecks = 0;
int gFailures = 0;
#define CHECK(cond) \
	do { \
		++gChecks; \
		if (!(cond)) { ++gFailures; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
	} while (0)

const char* kPackDefs = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [
    {"name": "testbot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10, "allowRawMovement": true}
  ],
  "unitDefs": [
    {"id": 1, "name": "bot", "health": 320, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4, "upright": true,
     "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 300, "radius": 10, "metalCost": 64, "energyCost": 640,
     "buildTime": 640},
    {"id": 2, "name": "scout", "health": 64, "speed": 90, "turnRate": 1200, "maxAcc": 0.2, "maxDec": 0.4, "upright": true,
     "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true, "mass": 100, "radius": 10, "metalCost": 16, "energyCost": 160,
     "buildTime": 160},
    {"id": 30, "name": "fac", "xsize": 12, "zsize": 12, "yardmap": "oooooo eeeeee eeeeee eeeeee eeeeee eeeeee", "health": 2000,
     "metalCost": 500, "energyCost": 900, "buildTime": 3000, "radius": 48, "maxHeightDif": 20, "isBuilding": true, "isFactory": true,
     "builder": true, "workerTime": 150, "canMove": true, "buildOptions": ["scout", "bot"]},
    {"id": 7, "name": "packbot", "faction": "Tinkers", "tags": ["builtby:fac", "walker", "tech1"], "health": 100, "speed": 80,
     "turnRate": 1200, "maxAcc": 0.2, "maxDec": 0.4, "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true,
     "mass": 100, "radius": 10, "metalCost": 16, "energyCost": 160, "buildTime": 160},
    {"id": 8, "name": "packtank", "faction": "tinkers", "tags": ["tech2"], "health": 100, "speed": 80,
     "turnRate": 1200, "maxAcc": 0.2, "maxDec": 0.4, "upright": true, "xsize": 4, "zsize": 4, "moveDef": "testbot2", "canMove": true,
     "mass": 100, "radius": 10, "metalCost": 16, "energyCost": 160, "buildTime": 160},
    {"id": 31, "name": "packfac", "faction": "tinkers", "buildTags": "(builtby:fac | tinkers) - tech2 - factory", "xsize": 12, "zsize": 12,
     "yardmap": "oooooo eeeeee eeeeee eeeeee eeeeee eeeeee", "health": 2000, "radius": 48, "isBuilding": true, "isFactory": true,
     "builder": true, "workerTime": 150, "canMove": true},
    {"id": 40, "name": "lifter", "transportTags": "builtby:fac - bot", "health": 100, "xsize": 4, "zsize": 4, "canMove": true,
     "canFly": true, "radius": 10, "speed": 150, "turnRate": 400, "maxAcc": 0.1, "maxDec": 0.4,
     "air": {"wantedHeight": 60, "transportCapacity": 4, "transportSize": 4, "transportMass": 1000}}
  ]
})";

const char* kPackCombat = R"({
  "schema": "barsim.combatdefs.v1",
  "armorTypes": ["default"],
  "weaponDefs": [{"id": 1, "name": "gun", "type": "Cannon", "damages": [10], "range": 300}],
  "units": [
    {"id": 1, "name": "bot", "modCategories": ["surface", "mobile"]},
    {"id": 2, "name": "scout", "modCategories": ["surface", "mobile"]},
    {"id": 30, "name": "fac", "modCategories": ["surface"]},
    {"id": 7, "name": "packbot", "modCategories": ["surface", "mobile"],
     "weapons": [{"def": "gun", "badTargets": [], "onlyTargets": [], "targetPriorityTags": ["factory", "mobile - packbot"]}]},
    {"id": 8, "name": "packtank", "modCategories": ["surface", "mobile"],
     "weapons": [{"def": "gun", "badTargets": [], "onlyTargets": [], "onlyTargetTags": "tinkers | fac"}]},
    {"id": 31, "name": "packfac", "modCategories": ["surface"]}
  ]
})";

std::string Names(const DefTable& defs, const std::vector<int>& ids) {
	std::string out;
	for (const int id : ids) out += (out.empty() ? "" : " ") + (defs.Find(id) ? defs.Find(id)->name : "?");
	return out;
}

std::string Matched(const DefTable& defs, const std::string& expr, std::string* error = nullptr) {
	std::vector<uint8_t> out;
	std::string e;
	if (!defs.MatchTags(expr, out, e)) { if (error) *error = e; return "error"; }
	std::string names;
	for (size_t i = 0; i < out.size(); ++i) if (out[i]) names += (names.empty() ? "" : " ") + defs.unitDefs[i].name;
	return names;
}

void TestGrammar() {
	DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(kPackDefs, error));
	// left to right, no precedence
	CHECK(Matched(defs, "bot | scout & packbot") == "");
	CHECK(Matched(defs, "bot | (scout & packbot)") == "bot");
	CHECK(Matched(defs, "builtby:fac") == "bot scout packbot");
	CHECK(Matched(defs, "builtby:fac - bot") == "scout packbot");
	CHECK(Matched(defs, "BuiltBy:FAC & Tinkers") == "packbot");     // lower case throughout
	CHECK(Matched(defs, "factory") == "fac packfac");
	CHECK(Matched(defs, "air | transport") == "lifter");
	CHECK(Matched(defs, " ( ( tech1 ) | tech2 ) ") == "packbot packtank");
	// errors say what is wrong
	for (const char* bad : {"", "bot |", "(bot", "bot)", "bot $ scout", "bot scout", "nosuchtag", "| bot", "()"}) {
		std::string why;
		CHECK(Matched(defs, bad, &why) == "error" && !why.empty());
	}
	std::vector<uint8_t> out;
	CHECK(defs.MatchTags("bot | nosuchtag", out, error, true) && out[0] == 1);
	std::string deep(70, '(');
	CHECK(Matched(defs, deep + "bot" + std::string(70, ')')) == "error");
	CHECK(defs.HasTag(defs.unitDefs[3], "TINKERS") && !defs.HasTag(defs.unitDefs[0], "tinkers"));

	// a pack that names a tag nobody has fails to load, loudly
	std::string text = kPackDefs;
	const std::string expr = "(builtby:fac | tinkers) - tech2 - factory";
	text.replace(text.find(expr), expr.size(), "tinkerz");
	DefTable broken;
	CHECK(broken.LoadJsonText(text, error) && broken.LoadCombatDefsJsonText(kPackCombat, error) == false &&
	      error.find("packfac buildTags") != std::string::npos && error.find("tinkerz") != std::string::npos);
}

void TestPackUnits() {
	DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(kPackDefs, error) && defs.LoadCombatDefsJsonText(kPackCombat, error));
	const UnitDef* fac = defs.FindByName("fac");
	const UnitDef* packfac = defs.FindByName("packfac");
	// the named options first, as named; then the pack unit that says builtby:fac
	CHECK(Names(defs, fac->buildOptions) == "scout bot packbot");
	// what the base factory builds and the pack's own, less its tech2 unit and factories
	CHECK(Names(defs, packfac->buildOptions) == "bot scout packbot");
	CHECK(defs.FindByName("bot")->buildOptions.empty());

	// transports carry what their tags match, nothing else
	const UnitDef* lifter = defs.FindByName("lifter");
	CHECK(Names(defs, lifter->transportable) == "scout packbot");
	CHECK(defs.CanCarry(*lifter, 2) && defs.CanCarry(*lifter, 7) && !defs.CanCarry(*lifter, 1) && !defs.CanCarry(*lifter, 8));
	CHECK(defs.CanCarry(*fac, 1));   // no transportTags: no rule

	// target tags: one more category bit per expression
	const CombatDefs& c = defs.combat;
	CHECK(c.categories.size() == 2 + 3);   // mobile, surface; three expressions
	const UnitDefWeapon& prio = c.units[3].weapons[0];
	const UnitDefWeapon& only = c.units[4].weapons[0];
	auto cat = [&](const char* name) { return defs.CombatOf(*defs.FindByName(name))->category; };
	// packbot: prefers factories, then mobile units but itself; nothing else
	CHECK((cat("fac") & prio.onlyTargetCat) && (cat("packfac") & prio.onlyTargetCat) && (cat("bot") & prio.onlyTargetCat));
	CHECK(!(cat("packbot") & prio.onlyTargetCat));
	CHECK((cat("bot") & prio.badTargetCat) && (cat("packtank") & prio.badTargetCat) && !(cat("fac") & prio.badTargetCat));
	// packtank: the pack's units and the base factory only
	CHECK((cat("packbot") & only.onlyTargetCat) && (cat("packfac") & only.onlyTargetCat) && (cat("fac") & only.onlyTargetCat));
	CHECK(!(cat("bot") & only.onlyTargetCat) && !(cat("scout") & only.onlyTargetCat) && only.badTargetCat == 0);
	// the named categories keep their bits
	CHECK(c.CategoryBit("surface") == 2u && c.CategoryBit("mobile") == 1u && (cat("bot") & 3u) == 3u);
	// loading again gives the same (no bits added twice)
	DefTable again;
	CHECK(again.LoadJsonText(kPackDefs, error) && again.LoadCombatDefsJsonText(kPackCombat, error) && again.combat.categories.size() == 5);

	// the base factory builds the pack's unit
	Sim sim;
	CHECK(sim.Init(Map::Flat(64, 64, 10.0f), std::move(defs), error));
	CHECK(sim.SetTeamResource(0, "ms", 5000.0f) && sim.SetTeamResource(0, "es", 5000.0f));
	CHECK(sim.SetTeamResource(0, "m", 1000.0f) && sim.SetTeamResource(0, "e", 2000.0f));
	const int id = sim.CreateUnit(30, 0, 256.0f, 200.0f, 0);
	CHECK(id >= 0 && sim.GetUnit(id)->factory.buildOptions.count(-7) == 1);
	CHECK(sim.GiveOrder(id, Command::Produce(7)));
	CHECK(!sim.GiveOrder(id, Command::Produce(8)));    // not one of its options
	const size_t before = sim.UnitCount();
	for (int f = 0; f < 600 && sim.UnitCount() == before; ++f) sim.Step();
	CHECK(sim.UnitCount() == before + 1);
}

std::string ReadFile(const std::string& path) {
	std::ifstream in(path, std::ios::binary);
	std::stringstream ss;
	ss << in.rdbuf();
	return ss.str();
}

// The hard rule: BAR's data resolves to what it did before tags existed.
void TestEquivalence(const std::string& dir) {
	const std::string defsText = ReadFile(dir + "/defs.json");
	const std::string combatText = ReadFile(dir + "/combat_defs.json");
	if (defsText.empty() || combatText.empty()) { std::printf("TAGS_EQUIVALENCE_SKIPPED %s (no defs.json/combat_defs.json)\n", dir.c_str()); return; }
	DefTable defs;
	std::string error;
	const bool loaded = defs.LoadJsonText(defsText, error) && defs.LoadCombatDefsJsonText(combatText, error);
	if (!loaded) std::printf("  %s: %s\n", dir.c_str(), error.c_str());
	CHECK(loaded);
	if (!loaded) return;
	const int failuresBefore = gFailures;
	size_t lists = 0, options = 0, weapons = 0, declared = 0;
	std::vector<uint8_t> match;
	for (const UnitDef& ud : defs.unitDefs) {
		if (!ud.declaredTags.empty() || !ud.buildTags.empty() || !ud.transportTags.empty()) ++declared;
		// the list as names alone give it (DefTable::ResolveBuildOptions before tags)
		std::vector<int> named;
		std::string expr;
		for (const std::string& name : ud.buildOptionNames) {
			if (const UnitDef* b = defs.FindByName(name)) named.push_back(b->id);
			expr += (expr.empty() ? "" : " | ") + name;
		}
		CHECK(ud.buildOptions == named);
		if (ud.buildOptions != named) std::printf("  %s: %s build list %s, named %s\n", dir.c_str(), ud.name.c_str(), Names(defs, ud.buildOptions).c_str(), Names(defs, named).c_str());
		CHECK(ud.transportable.empty());
		if (named.empty()) continue;
		++lists;
		options += named.size();
		// the same units through the tag reader, and through builtby:<name>
		std::set<int> want(named.begin(), named.end()), got, by;
		CHECK(defs.MatchTags(expr, match, error, true));
		for (size_t i = 0; i < match.size(); ++i) if (match[i]) got.insert(defs.unitDefs[i].id);
		CHECK(got == want);
		CHECK(defs.MatchTags("builtby:" + ud.name, match, error, true));
		for (size_t i = 0; i < match.size(); ++i) if (match[i]) by.insert(defs.unitDefs[i].id);
		CHECK(by == want);
	}
	// combat: masks as the names give them, no extra bits, and the reader agrees
	const CombatDefs& c = defs.combat;
	CHECK(c.categories.size() <= 32);
	for (const std::string& name : c.categories) CHECK(name.compare(0, 5, "tags(") != 0);
	auto unitsIn = [&](uint32_t mask) {
		std::set<int> s;
		for (const UnitDef& ud : defs.unitDefs) if (const CombatUnitDef* cu = defs.CombatOf(ud)) if (cu->category & mask) s.insert(ud.id);
		return s;
	};
	auto unitsOf = [&](const std::vector<std::string>& names) {
		std::string expr;
		for (const std::string& n : names) expr += (expr.empty() ? "" : " | ") + n;
		std::set<int> s;
		if (expr.empty()) return s;
		CHECK(defs.MatchTags(expr, match, error, true));
		for (size_t i = 0; i < match.size(); ++i) if (match[i] && defs.CombatOf(defs.unitDefs[i])) s.insert(defs.unitDefs[i].id);
		return s;
	};
	for (const CombatUnitDef& cu : c.units) {
		CHECK(cu.category == c.CategoryMask(cu.categoryNames));
		for (const UnitDefWeapon& w : cu.weapons) {
			++weapons;
			CHECK(w.onlyTargetTags.empty() && w.badTargetTags.empty());
			CHECK(w.badTargetCat == c.CategoryMask(w.badTargetNames));
			CHECK(w.onlyTargetCat == (w.onlyTargetNames.empty() ? 0xffffffffu : c.CategoryMask(w.onlyTargetNames)));
			// a category list as a tag expression picks the units its mask picks
			if (!w.onlyTargetNames.empty()) CHECK(unitsOf(w.onlyTargetNames) == unitsIn(w.onlyTargetCat));
			if (!w.badTargetNames.empty()) CHECK(unitsOf(w.badTargetNames) == unitsIn(w.badTargetCat));
		}
	}
	// Recoil's data (DefTable::UseRecoilExactData) is the same with and without tags
	defs.UseRecoilExactData(true);
	for (const CombatUnitDef& cu : c.units) CHECK(cu.category == c.CategoryMask(cu.categoryNames));
	defs.UseRecoilExactData(false);
	CHECK(declared == 0);
	std::printf("TAGS_EQUIVALENCE %s %s units=%zu build_lists=%zu build_options=%zu weapons=%zu categories=%zu declared=%zu\n",
	            gFailures == failuresBefore ? "PASS" : "FAIL", dir.c_str(), defs.unitDefs.size(), lists, options, weapons, c.categories.size(), declared);
}

}  // namespace

int main(int argc, char** argv) {
	TestGrammar();
	TestPackUnits();
	for (int i = 1; i < argc; ++i) TestEquivalence(argv[i]);
	std::printf("BARSIM_TAGS_TESTS %s checks=%d failures=%d\n", gFailures == 0 ? "PASS" : "FAIL", gChecks, gFailures);
	return gFailures == 0 ? 0 : 1;
}
