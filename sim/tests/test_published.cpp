// BAR native simulation, Godot binding: what a snapshot says (sim/godot/
// barsim_published.h), made on the step's thread (barsim_step_ahead.h) while this
// one reads what was told before. Headless; run under -fsanitize=thread as well.
// What is told step by step, by differences alone, is what would be told of the
// same simulation by somebody who has never seen it.
#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "barsim/sim.h"
#include "barsim_published.h"
#include "barsim_step_ahead.h"

using namespace barsim;
using namespace barsim_godot;

namespace {

int gChecks = 0, gFailures = 0;
#define CHECK(cond) do { ++gChecks; if (!(cond)) { if (++gFailures < 40) std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

const char* kDefs = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [
    {"name": "bot2", "footprintX": 2, "footprintZ": 2, "maxSlope": 36, "maxWaterDepth": 22, "crushStrength": 10, "allowRawMovement": true},
    {"name": "tank3", "footprintX": 3, "footprintZ": 3, "maxSlope": 18, "maxWaterDepth": 22, "crushStrength": 30}
  ],
  "unitDefs": [
    {"id": 1, "name": "bot", "health": 300, "speed": 60, "turnRate": 1200, "maxAcc": 0.12, "maxDec": 0.4,
     "turnInPlace": true, "turnInPlaceSpeedLimit": 1.0, "turnInPlaceAngleLimit": 90, "upright": true,
     "xsize": 4, "zsize": 4, "moveDef": "bot2", "canMove": true, "mass": 300},
    {"id": 2, "name": "tank", "health": 900, "speed": 75, "rSpeed": 40, "turnRate": 400, "maxAcc": 0.04, "maxDec": 0.1,
     "turnInPlace": false, "turnInPlaceSpeedLimit": 1.2, "xsize": 6, "zsize": 6, "moveDef": "tank3", "canMove": true, "mass": 900},
    {"id": 3, "name": "wall", "health": 2000, "xsize": 8, "zsize": 8, "onoffable": true, "activateWhenBuilt": true},
    {"id": 4, "name": "carrier", "health": 900, "speed": 50, "turnRate": 400, "maxAcc": 0.04, "maxDec": 0.1, "turnInPlace": false,
     "xsize": 6, "zsize": 6, "moveDef": "tank3", "canMove": true, "mass": 2000}
  ]
})";
const char* kFeatureDefs = R"({"schema": "barsim.feature_defs.v1", "featureDefs": [
    {"id": 10, "name": "tree", "mass": 20, "health": 0.1, "crushResistance": 20, "xsize": 2, "zsize": 2, "blocking": true, "metal": 0, "energy": 250, "radius": 20, "height": 150, "upright": true},
    {"id": 11, "name": "rock", "mass": 500, "health": 400, "xsize": 4, "zsize": 4, "blocking": true, "metal": 12, "energy": 0, "radius": 24, "height": 20}]})";

// What somebody who follows the differences has: the fields a difference names are
// taken, the rest stays. (What the binding does with its rows.)
struct Follower {
	std::map<int, UnitView> units;
	std::map<int, FeatureSeen> features;

	void Units(const UnitsView& view, const UnitsView& before) {
		for (const int id : view.removed) CHECK(units.erase(id) == 1);
		if (view.same_members) {
			CHECK(view.units.size() == before.units.size());
			for (size_t i = 0; i < view.units.size(); ++i) CHECK(view.units[i].id == before.units[i].id);
		}
		for (const UnitView& v : view.units) {
			if (!v.row_kept) { units[v.id] = v; continue; }
			CHECK(units.count(v.id) == 1);
			UnitView& w = units[v.id];
			CHECK(w.generation == v.generation && w.def == v.def && w.team == v.team && w.sight == v.sight);
			const uint32_t f = v.fields;
			if (f & UnitView::POSITION) w.pos = v.pos;
			if (f & UnitView::VELOCITY) w.velocity = v.velocity;
			if (f & UnitView::HEADING) w.heading = v.heading;
			if (f & UnitView::HEALTH) w.health = v.health;
			if (f & UnitView::MAX_HEALTH) w.max_health = v.max_health;
			if (f & UnitView::BUILD) w.build = v.build;
			if (f & UnitView::SPEED) w.speed = v.speed;
			if (f & UnitView::PARALYZE) w.paralyze = v.paralyze;
			if (f & UnitView::BITS) w.bits = v.bits;
			if (f & UnitView::QUEUE) w.queue = v.queue;
			if (f & UnitView::MORE) w.more = v.more;
			if (f & UnitView::SELF_D) w.self_d = v.self_d;
			if (f & UnitView::FIRE) w.fire = v.fire;
			if (f & UnitView::MOVE) w.move = v.move;
			if (f & UnitView::EXPERIENCE) w.experience = v.experience;
			if (f & UnitView::ALLY) w.ally_team = v.ally_team;
		}
	}

	void Features(const FeaturesView& view) {
		for (const int id : view.removed) CHECK(features.erase(id) == 1);
		for (const FeatureChange& change : view.changed) features[change.id] = change.now;
		CHECK(features.size() == view.count);
	}
};

bool same(const Vec3& a, const Vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

void CheckUnits(const Sim& sim, int ally, const std::vector<int32_t>& generations, const Follower& follower) {
	UnitsView scratch, never;
	MakeUnits(sim, ally, generations, never, scratch);
	CHECK(scratch.units.size() == follower.units.size());
	for (const UnitView& v : scratch.units) {
		CHECK(!v.row_kept);
		const auto it = follower.units.find(v.id);
		CHECK(it != follower.units.end());
		if (it == follower.units.end()) continue;
		const UnitView& w = it->second;
		CHECK(same(w.pos, v.pos) && same(w.velocity, v.velocity) && w.heading == v.heading && w.speed == v.speed);
		CHECK(w.health == v.health && w.max_health == v.max_health && w.build == v.build && w.paralyze == v.paralyze && w.experience == v.experience);
		CHECK(w.bits == v.bits && w.more == v.more && w.queue == v.queue && w.self_d == v.self_d && w.fire == v.fire && w.move == v.move);
		CHECK(w.sight == v.sight && w.def == v.def && w.team == v.team && w.ally_team == v.ally_team && w.generation == v.generation);
	}
}

void CheckFeatures(const Sim& sim, const Follower& follower) {
	FeaturesView scratch;
	MakeFeatures(sim, true, {}, scratch);
	CHECK(scratch.changed.size() == follower.features.size());
	for (const FeatureChange& change : scratch.changed) {
		const auto it = follower.features.find(change.id);
		CHECK(it != follower.features.end());
		if (it == follower.features.end()) continue;
		// (health and contents follow twice a second)
		CHECK(std::equal(change.now.v, change.now.v + 14, it->second.v) && std::equal(std::begin(change.now.i), std::end(change.now.i), it->second.i));
	}
}

// A crowd through which walls come and go, units die, change hands, hide and are
// carried, seen by one side or by everybody; the step and what is told of it on a
// thread. `touch`: every so often something is done to the simulation after the
// step, so that what was made of it no longer holds.
void Battle(int ally, bool fog, bool touch, int frames) {
	Sim sim;
	DefTable defs;
	std::string error;
	CHECK(defs.LoadJsonText(kDefs, error) && defs.LoadFeatureDefsJsonText(kFeatureDefs, error));
	std::vector<float> corners(257 * 257, 12.0f);
	Map map;
	CHECK(Map::FromCorners(256, 256, std::move(corners), map, error));
	CHECK(sim.Init(std::move(map), std::move(defs), error));
	CHECK(sim.SetAllyTeam(0, 0) && sim.SetAllyTeam(1, 1));
	SensorDef eyes;
	eyes.losRadius = 320.0f; eyes.airLosRadius = 400.0f; eyes.losHeight = eyes.radarHeight = 20.0f; eyes.radarRadius = 1200; eyes.canCloak = true; eyes.decloakDistance = 10.0f;
	for (int def = 1; def <= 4; ++def) sim.SetSensorDef(def, eyes);
	if (fog) {
		LosConfig config;
		config.losMipLevel = 3; config.airMipLevel = 4; config.radarMipLevel = 3;
		config.numAllyTeams = 2;
		CHECK(sim.EnableLos(config));
	}
	std::vector<int> units;
	std::vector<int32_t> generations;
	const auto created = [&] {
		for (const Sim::UnitEvent& ev : sim.TakeUnitEvents()) {
			if (ev.type != Sim::UnitEvent::Created || ev.id < 0) continue;
			if (size_t(ev.id) >= generations.size()) generations.resize(size_t(ev.id) + 1, 0);
			++generations[size_t(ev.id)];
		}
	};
	for (int i = 0; i < 120; ++i) {
		const bool left = i < 60;
		units.push_back(sim.CreateUnit(i % 20 == 19 ? 4 : 1 + (i % 3 == 0), left ? 0 : 1, (left ? 260.0f : 1500.0f) + float(i % 6) * 40.0f, 500.0f + float((i % 60) / 6) * 40.0f, left ? 16384 : -16384));
	}
	for (int i = 0; i < 60; ++i) sim.CreateFeature(i % 4 == 0 ? 1 : 0, 640.0f + float((i * 37) % 700), 420.0f + float((i * 53) % 500), 0, &error, -1, -1);
	created();
	StepAhead ahead;
	Published<UnitsView> published;
	Published<FlightView> flight;
	std::vector<FeatureSeen> told;
	FeaturesView features;
	Follower follower;
	std::vector<int> walls;
	int seen_fields = 0, remade = 0, carried = 0, hidden = 0, contacts = 0, changed_hands = 0;
	uint64_t total = 0;
	for (int f = 0; f < frames; ++f) {
		// between two steps, as orders are given
		if (f % 40 == 5)
			for (size_t i = 0; i < units.size(); ++i)
				if (sim.GetUnit(units[i]) != nullptr) sim.GiveOrder(units[i], Command::Move(((i < 60) != ((f / 40) % 4 >= 2) ? 1560.0f : 320.0f) + float(i % 7) * 30.0f, 520.0f + float(i % 11) * 33.0f, 0));
		if (f % 25 == 12) {
			walls.push_back(sim.CreateUnit(3, f % 2, 800.0f + float((f * 7) % 300), 450.0f + float((f * 11) % 480), 0));
			if (walls.size() > 4) { sim.KillUnit(walls.front(), false, true); walls.erase(walls.begin()); }
		}
		if (f % 30 == 20) sim.KillUnit(units[size_t(f * 7) % units.size()], false, false);
		if (f % 45 == 33) changed_hands += sim.ChangeUnitTeam(units[size_t(f * 3) % units.size()], (f / 45) % 2, true);
		if (f % 50 == 30) {
			const int carrier = units[19], load = units[2];
			if (sim.GetUnit(carrier) != nullptr && sim.GetUnit(load) != nullptr) carried += sim.AttachUnit(carrier, load, 0, true);
		}
		if (f % 35 == 7 && sim.GetUnit(units[5]) != nullptr) sim.SetUnitHealth(units[5], 100.0f + float(f % 90));
		created();
		const uint64_t touches = ahead.Touches();
		ahead.Begin([&] {
			sim.Step();
			created();
			MakeUnits(sim, ally, generations, published.told, published.next);
			published.fresh = true;
			MakeFlight(sim, ally, flight.next);
			MakeFeatures(sim, false, told, features);
		});
		// meanwhile what was told is read here
		for (const UnitView& v : published.told.units) total += uint64_t(v.id) + uint64_t(v.fields);
		for (const int id : published.told.changed) total += published.told.Find(id) != nullptr;
		for (const auto& ghost : published.told.ghosts) total += uint64_t(ghost.second.shown);
		for (const FeatureSeen& seen : told) total += uint64_t(seen.told);
		ahead.Settle();
		if (touch && f % 3 == 1) {
			ahead.Touch();
			if (f % 2 == 0) sim.KillUnit(units[size_t(f * 5) % units.size()], false, false);
			else if (sim.GetUnit(units[size_t(f) % units.size()]) != nullptr) sim.SetUnitHealth(units[size_t(f) % units.size()], 55.0f);
			created();
		}
		if (ahead.Touches() != touches) {
			MakeUnits(sim, ally, generations, published.told, published.next);
			MakeFeatures(sim, false, told, features);
			++remade;
		}
		published.Take();
		flight.Take();
		CHECK(published.told.frame == sim.Frame() && published.told.serial == uint32_t(f + 1));
		CHECK(flight.told.frame == sim.Frame());
		follower.Units(published.told, published.next);
		for (const FeatureChange& change : features.changed) {
			if (size_t(change.id) >= told.size()) told.resize(size_t(change.id) + 16);
			told[size_t(change.id)] = change.now;
		}
		for (const int id : features.removed) told[size_t(id)] = FeatureSeen();
		follower.Features(features);
		CheckUnits(sim, ally, generations, follower);
		CheckFeatures(sim, follower);
		for (const UnitView& v : published.told.units) {
			seen_fields += v.row_kept && v.fields != 0;
			contacts += v.sight > 1;
			hidden += v.more >> 3 != 0;
		}
	}
	CHECK(total > 0 && seen_fields > 0 && changed_hands > 0);
	CHECK((remade > 0) == touch);
	if (fog) CHECK(contacts > 0);
	CHECK(carried > 0 && hidden > 0);
}

}  // namespace

int main() {
	Battle(-1, false, false, 260);
	Battle(0, true, false, 260);
	Battle(1, true, true, 260);
	std::printf("BARSIM_PUBLISHED_TESTS checks=%d failures=%d\n", gChecks, gFailures);
	return gFailures == 0 ? 0 : 1;
}
