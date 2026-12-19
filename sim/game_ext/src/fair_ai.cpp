// BAR native simulation: a fair computer opponent (AI-FAIR). GPL v2 or later, as sim/.
// What it does and why it is fair: barsim/fair_ai.h.
#include "barsim/fair_ai.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "barsim/build.h"
#include "barsim/team.h"
#include "barsim/weapon.h"

namespace barsim {

namespace {

// BAR's real units per faction (names of its unit files). A name the match's
// data does not have is left out.
struct FactionUnits {
	const char* commander;
	const char* mex;
	const char* solar;
	const char* wind;
	const char* tower;
	const char* factory[2];     // bot lab, vehicle plant
	const char* con[2];
	const char* scout[2];
	const char* army[2][5];     // cycled in this order
};
const FactionUnits kFactions[] = {
	{"armcom", "armmex", "armsolar", "armwin", "armllt", {"armlab", "armvp"}, {"armck", "armcv"}, {"armflea", "armfav"},
	 {{"armpw", "armpw", "armrock", "armham", "armwar"}, {"armflash", "armstump", "armstump", "armjanus", "armstump"}}},
	{"corcom", "cormex", "corsolar", "corwin", "corllt", {"corlab", "corvp"}, {"corck", "corcv"}, {"corak", "corfav"},
	 {{"corak", "corak", "corthud", "corstorm", "corthud"}, {"corgator", "corraid", "corraid", "corlevlr", "corraid"}}},
	{"legcom", "legmex", "legsolar", "legwin", "leglht", {"leglab", "legvp"}, {"legck", "legcv"}, {"leggob", "legscout"},
	 {{"leggob", "leggob", "leglob", "legbal", "legkark"}, {"leghelios", "leggat", "leggat", "legbar", "leggat"}}},
};

float Dist2(const Vec3& a, const Vec3& b) {
	const float dx = a.x - b.x, dz = a.z - b.z;
	return dx * dx + dz * dz;
}

bool CanBuild(const UnitDef* builder, int defId) {
	return builder != nullptr && std::find(builder->buildOptions.begin(), builder->buildOptions.end(), defId) != builder->buildOptions.end();
}

int DefId(const Sim& sim, const char* name) {
	const UnitDef* d = sim.Defs().FindByName(name);
	return d != nullptr ? d->id : -1;
}

void FootprintSquares(const UnitDef& d, int facing, int& xs, int& zs) {
	xs = (facing & 1) ? d.zsize : d.xsize;
	zs = (facing & 1) ? d.xsize : d.zsize;
}

constexpr unsigned kSeen = LOS_INLOS | LOS_INRADAR;

}  // namespace

bool FairAISettings::ForLevel(const std::string& level, FairAISettings& out) {
	out = FairAISettings();
	if (level == "easy" || level.empty()) return true;
	if (level == "medium") {
		out.workers = 4;
		out.extractors = 10;
		out.defences = 3;
		out.battlegroups = 3;
		out.unitsPerGroup = 8;
		out.thinkEvery = 10;
		out.planAhead = 12.0f;
		out.expandRadius = 3200.0f;
		return true;
	}
	return false;
}

void FairAI::GameFrame(Sim& sim) {
	if (failed_ || s_.thinkEvery <= 0) return;
	if (((sim.Frame() + team_ * 3) % s_.thinkEvery) != 0) return;
	const Team* t = sim.GetTeam(team_);
	if (t == nullptr || t->isDead) return;
	if (!ready_) Init(sim);
	if (!ready_) return;
	Think(sim);
}

void FairAI::Init(Sim& sim) {
	// the team's commander (or any unit of it) says the faction and the base
	const Unit* first = nullptr;
	for (const int id : sim.ActiveUnits()) {
		const Unit* u = sim.GetUnit(id);
		if (u == nullptr || u->team != team_ || u->isDead) continue;
		for (int f = 0; f < int(std::size(kFactions)); ++f) {
			if (u->def->name == kFactions[f].commander) { first = u; faction_ = f; break; }
		}
		if (first != nullptr) break;
	}
	if (first == nullptr) {
		if (sim.Frame() > 30 * 60) failed_ = true;   // a minute without a commander: nothing to play
		return;
	}
	const FactionUnits& fu = kFactions[faction_];
	const int k = s_.factoryKind == 1 ? 1 : 0;
	commanderDef_ = DefId(sim, fu.commander);
	mexDef_ = DefId(sim, fu.mex);
	solarDef_ = DefId(sim, fu.solar);
	windDef_ = DefId(sim, fu.wind);
	towerDef_ = DefId(sim, fu.tower);
	factoryDef_ = DefId(sim, fu.factory[k]);
	conDef_ = DefId(sim, fu.con[k]);
	scoutDef_ = DefId(sim, fu.scout[k]);
	armyDefs_.clear();
	for (const char* name : fu.army[k]) {
		const int id = DefId(sim, name);
		if (id >= 0) armyDefs_.push_back(id);
	}
	base_ = first->pos;
	const Map& map = sim.GetMap();
	const float w = float(map.mapx * SQUARE_SIZE), h = float(map.mapy * SQUARE_SIZE);
	// what every player knows: the other start is across the map
	enemyGuess_ = Vec3(w - base_.x, base_.y, h - base_.z);
	float dx = enemyGuess_.x - base_.x, dz = enemyGuess_.z - base_.z;
	float len = std::sqrt(dx * dx + dz * dz);
	if (len < 1.0f) { dx = 0.0f; dz = 1.0f; len = 1.0f; enemyGuess_ = Vec3(w * 0.5f, base_.y, h - 64.0f); }
	dx /= len; dz /= len;
	gather_ = Vec3(base_.x + dx * 380.0f, base_.y, base_.z + dz * 380.0f);
	gather_.x = std::min(std::max(gather_.x, 64.0f), w - 64.0f);
	gather_.z = std::min(std::max(gather_.z, 64.0f), h - 64.0f);
	if (std::fabs(dx) > std::fabs(dz)) facing_ = dx > 0.0f ? 1 : 3;
	else facing_ = dz > 0.0f ? 0 : 2;
	FindSpots(sim);
	ready_ = true;
}

// Metal spots as BAR's resource spot finder makes them: connected squares of
// metal, each spot the middle of its box. For each, the extractor position on
// the build grid that covers the most of its metal (Recoil's extraction circle:
// metal squares whose middle is nearer than the extractor radius).
void FairAI::FindSpots(Sim& sim) {
	spots_.clear();
	const MetalMap& mm = sim.GetMetalMap();
	const int sx = mm.GetSizeX(), sz = mm.GetSizeZ();
	const UnitDef* mex = sim.Defs().Find(mexDef_);
	if (sx <= 0 || sz <= 0 || mex == nullptr) return;
	float radius = mex->extractRange > 0.0f ? mex->extractRange : sim.Rules().extractorRadius;
	if (radius <= 0.0f) return;
	const float msq = METAL_MAP_SQUARE_SIZE;
	std::vector<int> comp(size_t(sx) * size_t(sz), -1);
	std::vector<int> stack;
	int next = 0;
	for (int z = 0; z < sz; ++z) {
		for (int x = 0; x < sx; ++x) {
			if (comp[size_t(z) * size_t(sx) + size_t(x)] >= 0 || mm.GetMetalAmount(x, z) <= 0.0f) continue;
			int minX = x, maxX = x, minZ = z, maxZ = z;
			float worth = 0.0f;
			stack.assign(1, z * sx + x);
			comp[size_t(z) * size_t(sx) + size_t(x)] = next;
			while (!stack.empty()) {
				const int c = stack.back();
				stack.pop_back();
				const int cx = c % sx, cz = c / sx;
				worth += mm.GetMetalAmount(cx, cz);
				minX = std::min(minX, cx); maxX = std::max(maxX, cx);
				minZ = std::min(minZ, cz); maxZ = std::max(maxZ, cz);
				for (int oz = -1; oz <= 1; ++oz) {
					for (int ox = -1; ox <= 1; ++ox) {
						const int nx = cx + ox, nz = cz + oz;
						if (nx < 0 || nz < 0 || nx >= sx || nz >= sz) continue;
						int& seen = comp[size_t(nz) * size_t(sx) + size_t(nx)];
						if (seen >= 0 || mm.GetMetalAmount(nx, nz) <= 0.0f) continue;
						seen = next;
						stack.push_back(nz * sx + nx);
					}
				}
			}
			++next;
			// a metal map (metal everywhere): no spots
			if (float(maxX - minX + 1) * msq > radius * 6.0f || float(maxZ - minZ + 1) * msq > radius * 6.0f) { spots_.clear(); return; }
			Spot s;
			s.x = (float(minX + maxX) * 0.5f + 0.5f) * msq;
			s.z = (float(minZ + maxZ) * 0.5f + 0.5f) * msq;
			s.worth = worth;
			spots_.push_back(s);
		}
	}
	const float r2 = radius * radius;
	for (Spot& s : spots_) {
		float best = 0.0f, bestD = 0.0f;
		for (float oz = -radius; oz <= radius; oz += msq) {
			for (float ox = -radius; ox <= radius; ox += msq) {
				const Vec3 p = sim.Pos2BuildPos(mexDef_, s.x + ox, s.z + oz, 0);
				const int x0 = std::max(0, int((p.x - radius) / msq)), x1 = std::min(sx - 1, int((p.x + radius) / msq));
				const int z0 = std::max(0, int((p.z - radius) / msq)), z1 = std::min(sz - 1, int((p.z + radius) / msq));
				float cover = 0.0f;
				for (int z = z0; z <= z1; ++z) {
					for (int x = x0; x <= x1; ++x) {
						const float mx = (float(x) + 0.5f) * msq - p.x, mz = (float(z) + 0.5f) * msq - p.z;
						if (mx * mx + mz * mz < r2) cover += mm.GetMetalAmount(x, z);
					}
				}
				const float d = Dist2(p, Vec3(s.x, 0.0f, s.z));
				if (cover > best || (cover == best && cover > 0.0f && d < bestD)) {
					best = cover; bestD = d;
					s.bx = p.x; s.by = p.y; s.bz = p.z; s.hasSite = true;
				}
			}
		}
	}
	// nearest the base first (ties in finding order)
	std::stable_sort(spots_.begin(), spots_.end(), [&](const Spot& a, const Spot& b) {
		return Dist2(Vec3(a.x, 0, a.z), base_) < Dist2(Vec3(b.x, 0, b.z), base_);
	});
}

void FairAI::Think(Sim& sim) {
	++stats_.thinks;
	const int frame = sim.Frame();
	// the numbers of this point of the match (FairAISettings::growEvery)
	const FairAISettings& base = s_;
	now_ = s_;
	if (s_.growEvery > 0) {
		const int steps = frame / s_.growEvery;
		now_.extractors = base.extractors + 2 * steps;
		now_.workers = std::min(std::max(base.workers, 8), base.workers + steps);
		now_.defences = std::min(std::max(base.defences, 6), base.defences + steps);
		now_.unitsPerGroup = std::min(base.unitsPerGroup * 2, base.unitsPerGroup + steps);
	}
	const Team* team = sim.GetTeam(team_);
	const int myAlly = sim.AllyTeamOf(team_);
	const DefTable& defs = sim.Defs();
	const Map& map = sim.GetMap();
	const float mapW = float(map.mapx * SQUARE_SIZE), mapH = float(map.mapy * SQUARE_SIZE);

	// ---- what the team has (in creation order) ----
	std::map<int, int> have;       // finished units by definition
	std::map<int, int> planned;    // nanoframes, unstarted build orders, factory entries
	float reservedM = 0.0f, reservedE = 0.0f;
	std::vector<int> builders, factories, army, nanoframes;
	struct Site { Vec3 p; int defId; };
	std::vector<Site> sites;       // structures ordered and not started
	for (const int id : sim.ActiveUnits()) {
		const Unit* u = sim.GetUnit(id);
		if (u == nullptr || u->team != team_ || u->isDead) continue;
		const UnitDef& d = *u->def;
		if (u->beingBuilt) {
			planned[d.id]++;
			reservedM += d.metalCost * (1.0f - u->buildProgress);
			reservedE += d.energyCost * (1.0f - u->buildProgress);
			nanoframes.push_back(id);
			continue;
		}
		have[d.id]++;
		if (d.isFactory) {
			factories.push_back(id);
			int entries = 0;
			for (const Command& c : u->queue) {
				if (c.id >= 0) continue;
				planned[-c.id]++;
				if (entries++ == 0 && u->factory.curBuild >= 0) continue;   // (its nanoframe is counted)
				if (const UnitDef* e = defs.Find(-c.id)) { reservedM += e->metalCost; reservedE += e->energyCost; }
			}
		} else if (d.isBuilder && d.canMove) {
			builders.push_back(id);
			if (!u->queue.empty() && u->queue.front().id < 0 && sim.GetUnitIsBuilding(id) < 0) {
				const Command& c = u->queue.front();
				planned[-c.id]++;
				if (const UnitDef* e = defs.Find(-c.id)) { reservedM += e->metalCost; reservedE += e->energyCost; }
				sites.push_back({c.Pos(), -c.id});
			}
		} else if (d.canMove && d.numWeapons > 0 && !d.isBuilder) {
			army.push_back(id);
		}
	}
	auto count = [&](int defId) { return defId < 0 ? 0 : have[defId] + planned[defId]; };
	const Unit* factory = nullptr;
	for (const int id : factories) {
		const Unit* f = sim.GetUnit(id);
		if (f->def->id == factoryDef_) { factory = f; break; }
	}
	const int factoryId = factory != nullptr ? factory->id : -1;

	// ---- intel: what the ally team sees, and the structures it saw ----
	struct Known { int id; int team; Vec3 pos; };
	std::vector<Known> visible;    // enemy ground units and structures seen now
	for (const int id : sim.ActiveUnits()) {
		const Unit* u = sim.GetUnit(id);
		if (u == nullptr || u->isDead || u->team == now_.gaiaTeam || sim.AllyTeamsAllied(myAlly, u->allyTeam)) continue;
		if (!sim.UnitVisibleTo(myAlly, *u, kSeen)) continue;
		if (u->immobile) seen_[id] = Remembered{u->team, u->pos};
		if (!u->isAir) visible.push_back({id, u->team, u->pos});
	}
	for (auto it = seen_.begin(); it != seen_.end();) {
		// gone only once the place is in sight again and the structure is not there
		bool gone = false;
		if (sim.IsPosInLos(it->second.pos, myAlly)) {
			const Unit* u = sim.GetUnit(it->first);
			gone = u == nullptr || u->isDead || u->team != it->second.team || !sim.UnitVisibleTo(myAlly, *u, kSeen) || Dist2(u->pos, it->second.pos) > 64.0f * 64.0f;
		}
		it = gone ? seen_.erase(it) : std::next(it);
	}
	std::vector<int> enemies;
	for (const int t : sim.TeamIds()) {
		const Team* et = sim.GetTeam(t);
		if (t == team_ || t == now_.gaiaTeam || et == nullptr || et->isDead || sim.AllyTeamsAllied(myAlly, sim.AllyTeamOf(t))) continue;
		enemies.push_back(t);
	}

	// ---- the budget: one pool, granted in priority order ----
	const float horizon = now_.planAhead;
	float availM = team->res.metal + team->resPrevIncome.metal * horizon - reservedM;
	float availE = team->res.energy + team->resPrevIncome.energy * horizon - reservedE;
	bool blocked = false;          // a request it could not pay for: nothing after it is granted
	std::vector<int> idle;         // builders free for a project (nothing to do, or assisting)
	for (const int id : builders) {
		const Unit* u = sim.GetUnit(id);
		if (u->queue.empty() || u->queue.front().id == CMD_GUARD) idle.push_back(id);
	}
	bool factoryIdle = factory != nullptr && factory->factory.curBuild < 0 && factory->factory.curBuildDefId == 0;
	if (factoryIdle) {
		for (const Command& c : factory->queue) if (c.id < 0) { factoryIdle = false; break; }
	}
	enum Grant { GRANTED, NO_MONEY, NO_WORKER };
	auto affordable = [&](int defId) {
		const UnitDef* d = defs.Find(defId);
		return d != nullptr && availM >= d->metalCost && availE >= d->energyCost;
	};
	auto spend = [&](int defId) {
		const UnitDef* d = defs.Find(defId);
		availM -= d->metalCost;
		availE -= d->energyCost;
		planned[defId]++;
	};
	const UnitDef* mexD = defs.Find(mexDef_);
	const float exR = mexD != nullptr ? (mexD->extractRange > 0.0f ? mexD->extractRange : sim.Rules().extractorRadius) : 0.0f;
	auto nearSpot = [&](const Vec3& p, float margin) {
		for (const Spot& s : spots_) if (Dist2(p, Vec3(s.x, 0, s.z)) < (exR + margin) * (exR + margin)) return true;
		return false;
	};
	// a free place on the build grid near `anchor`: open ground, no structure
	// within `gap` squares, off metal spots and other planned sites
	auto findSite = [&](int defId, const Vec3& anchor, int facing, int gap, Vec3& out) {
		const UnitDef* d = defs.Find(defId);
		if (d == nullptr) return false;
		int xs = 0, zs = 0;
		FootprintSquares(*d, facing, xs, zs);
		const float halfX = float(xs * SQUARE_SIZE) * 0.5f, halfZ = float(zs * SQUARE_SIZE) * 0.5f;
		const float margin = float((gap + 2) * SQUARE_SIZE);
		int tests = 0;
		auto tryAt = [&](float x, float z) {
			if (x - halfX < margin || z - halfZ < margin || x + halfX > mapW - margin || z + halfZ > mapH - margin) return false;
			const Vec3 p = sim.Pos2BuildPos(defId, x, z, facing);
			for (const Site& s : sites) {
				const UnitDef* o = defs.Find(s.defId);
				const float r = halfX + halfZ + (o != nullptr ? float((o->xsize + o->zsize) * SQUARE_SIZE) * 0.5f : 32.0f) + float(gap * SQUARE_SIZE);
				if (Dist2(p, s.p) < r * r * 0.5f) return false;
			}
			if (defId != mexDef_ && nearSpot(p, std::max(halfX, halfZ) + 8.0f)) return false;
			++tests;
			if (sim.TestUnitBuildSquare(defId, p, facing) != BUILDSQUARE_OPEN) return false;
			const int sx0 = int(p.x / float(SQUARE_SIZE)) - (xs >> 1) - gap, sz0 = int(p.z / float(SQUARE_SIZE)) - (zs >> 1) - gap;
			for (int qz = sz0; qz < sz0 + zs + 2 * gap; ++qz) {
				for (int qx = sx0; qx < sx0 + xs + 2 * gap; ++qx) {
					if (qx < 0 || qz < 0 || qx >= map.mapx || qz >= map.mapy) return false;
					const int obj = sim.GroundBlocked(qx, qz);
					if (obj < 0 || obj >= RECOIL_MAX_UNITS) continue;
					const Unit* b = sim.GetUnit(obj);
					if (b != nullptr && b->immobile) return false;
				}
			}
			out = p;
			return true;
		};
		const float step = 32.0f;
		for (int ring = 0; ring <= 40 && tests < 600; ++ring) {
			if (ring == 0) { if (tryAt(anchor.x, anchor.z)) return true; continue; }
			for (int i = -ring; i <= ring; ++i) {
				if (tryAt(anchor.x + float(i) * step, anchor.z - float(ring) * step)) return true;
				if (tryAt(anchor.x + float(i) * step, anchor.z + float(ring) * step)) return true;
			}
			for (int j = -ring + 1; j <= ring - 1; ++j) {
				if (tryAt(anchor.x - float(ring) * step, anchor.z + float(j) * step)) return true;
				if (tryAt(anchor.x + float(ring) * step, anchor.z + float(j) * step)) return true;
			}
		}
		return false;
	};
	auto hasIdleBuilderFor = [&](int defId) {
		for (const int id : idle) if (CanBuild(sim.GetUnit(id)->def, defId)) return true;
		return false;
	};
	// the nearest idle builder that can build it there (the commander stays near the base)
	auto orderBuild = [&](int defId, const Vec3& p, int facing) {
		int best = -1;
		float bestD = 0.0f;
		for (const int id : idle) {
			const Unit* u = sim.GetUnit(id);
			if (!CanBuild(u->def, defId)) continue;
			if (u->def->id == commanderDef_ && Dist2(p, base_) > now_.commanderLeash * now_.commanderLeash) continue;
			const float d = Dist2(u->pos, p);
			if (best < 0 || d < bestD) { best = id; bestD = d; }
		}
		if (best < 0) return false;
		if (!sim.GiveOrder(best, Command::Build(defId, p.x, p.y, p.z, facing))) { ++stats_.refusedOrders; return false; }
		++stats_.buildOrders;
		idle.erase(std::find(idle.begin(), idle.end(), best));
		sites.push_back({p, defId});
		return true;
	};
	auto requestStructure = [&](int defId, const Vec3& anchor, int facing, int gap) {
		if (blocked || defId < 0) return NO_MONEY;
		if (!affordable(defId)) { blocked = true; return NO_MONEY; }
		if (!hasIdleBuilderFor(defId)) return NO_WORKER;
		Vec3 p;
		if (!findSite(defId, anchor, facing, gap, p) || !orderBuild(defId, p, facing)) return NO_WORKER;
		spend(defId);
		return GRANTED;
	};
	auto requestUnit = [&](int defId) {
		if (blocked || defId < 0) return NO_MONEY;
		if (!affordable(defId)) { blocked = true; return NO_MONEY; }
		if (!factoryIdle || !CanBuild(factory->def, defId)) return NO_WORKER;
		if (!sim.GiveOrder(factoryId, Command::Produce(defId))) { ++stats_.refusedOrders; return NO_WORKER; }
		++stats_.produceOrders;
		factoryIdle = false;
		spend(defId);
		return GRANTED;
	};
	// the nearest free metal spot within reach that is not given up on
	auto requestMex = [&]() {
		if (blocked || mexDef_ < 0) return NO_MONEY;
		if (!affordable(mexDef_)) { blocked = true; return NO_MONEY; }
		if (!hasIdleBuilderFor(mexDef_)) return NO_WORKER;
		std::vector<int> near;
		for (int i = 0; i < int(spots_.size()); ++i) {
			const Spot& s = spots_[size_t(i)];
			if (!s.hasSite || Dist2(Vec3(s.x, 0, s.z), base_) > now_.expandRadius * now_.expandRadius) continue;
			const SpotTry& tr = spotTries_[i];
			if (tr.attempts >= 3 || (tr.attempts > 0 && frame < tr.retryFrame)) continue;
			const Vec3 p(s.bx, s.by, s.bz);
			bool taken = false;
			for (const Site& site : sites) if (site.defId == mexDef_ && Dist2(site.p, p) < exR * exR) taken = true;
			if (taken) continue;
			sim.GetUnitsInRectangle(Vec3(p.x - exR, 0, p.z - exR), Vec3(p.x + exR, 0, p.z + exR), near);
			for (const int id : near) {
				const Unit* u = sim.GetUnit(id);
				if (u == nullptr || u->isDead || !u->def->isExtractor) continue;
				if (u->team == team_ || sim.UnitVisibleTo(myAlly, *u, kSeen)) { taken = true; break; }
			}
			if (taken || sim.TestUnitBuildSquare(mexDef_, p, 0) == BUILDSQUARE_BLOCKED) continue;
			SpotTry& t = spotTries_[i];
			if (!orderBuild(mexDef_, p, 0)) {
				t.attempts = 3;              // refused (BAR's mex rule) or nobody may go there
				continue;
			}
			t.attempts++;
			t.retryFrame = frame + 30 * 90;
			spend(mexDef_);
			return GRANTED;
		}
		return NO_WORKER;
	};

	// ---- economy (high): extractors, energy, the factory, constructors ----
	const int mexWanted = now_.extractors;
	while (count(mexDef_) < std::min(2, mexWanted) && requestMex() == GRANTED) {}
	{
		const EnvResourceState& env = sim.Env();
		const float wind = std::min((env.minWindStrength + env.maxWindStrength) * 0.5f, 25.0f);
		const int gen = (windDef_ >= 0 && wind >= 9.0f) ? windDef_ : solarDef_;
		const float genValue = gen == windDef_ ? wind : 20.0f;
		for (int tries = 0; tries < 3 && gen >= 0; ++tries) {
			const float pendingE = float(planned[solarDef_ < 0 ? -1 : solarDef_]) * 20.0f + float(windDef_ < 0 ? 0 : planned[windDef_]) * wind;
			const bool stalling = team->res.energy < team->resStorage.energy * 0.15f && pendingE <= 0.0f;
			if (!(team->resPrevIncome.energy + pendingE < team->resPrevIncome.metal * 14.0f + 5.0f || stalling)) break;
			if (pendingE >= genValue * 3.0f) break;    // three under way are enough at once
			if (requestStructure(gen, base_, 0, 1) != GRANTED) break;
		}
	}
	// the factory makes the constructors (open-rts's command centre): the economy's
	// next want after the first extractors and energy
	if (count(factoryDef_) == 0) {
		const Vec3 anchor((base_.x * 2.0f + gather_.x) / 3.0f, base_.y, (base_.z * 2.0f + gather_.z) / 3.0f);
		requestStructure(factoryDef_, anchor, facing_, 4);
	}
	while (count(mexDef_) < mexWanted && requestMex() == GRANTED) {}
	if (factory != nullptr && count(conDef_) < now_.workers) requestUnit(conDef_);

	// ---- defence (medium): towers in front of the base ----
	if (have[mexDef_] >= 2 && count(factoryDef_) > 0) {
		for (int i = count(towerDef_); i < now_.defences; ++i) {
			const Vec3 anchor((base_.x + gather_.x) * 0.5f + float((i % 3) - 1) * 96.0f, base_.y, (base_.z + gather_.z) * 0.5f + float((i % 3) - 1) * 96.0f);
			if (requestStructure(towerDef_, anchor, facing_, 1) != GRANTED) break;
		}
	}

	// ---- offence (low): scouts and the army ----
	if (factory != nullptr) {
		// prune first so the counts are right
		for (Group& g : groups_) {
			g.units.erase(std::remove_if(g.units.begin(), g.units.end(), [&](int id) {
				const Unit* u = sim.GetUnit(id);
				return u == nullptr || u->isDead || u->team != team_;
			}), g.units.end());
		}
		scouts_.erase(std::remove_if(scouts_.begin(), scouts_.end(), [&](int id) {
			const Unit* u = sim.GetUnit(id);
			return u == nullptr || u->isDead || u->team != team_;
		}), scouts_.end());
		int attacking = 0, inAttack = 0;
		for (const Group& g : groups_) if (g.attacking) { ++attacking; inAttack += int(g.units.size()); }
		int queuedArmy = 0;
		for (const int d : armyDefs_) queuedArmy += planned[d];
		const int scoutsQueued = scoutDef_ >= 0 ? planned[scoutDef_] : 0;
		if (int(scouts_.size()) + std::min(scoutsQueued, now_.scouts) < now_.scouts) {
			requestUnit(scoutDef_);
		} else if (!armyDefs_.empty()) {
			int need = std::max(0, now_.battlegroups - attacking) * now_.unitsPerGroup - (int(army.size()) - inAttack - int(scouts_.size())) - queuedArmy;
			// metal piling up: spend it as a player would, on guards for the base
			// (they fill the next group when one is free)
			if (need <= 0 && team->res.metal > team->resStorage.metal * 0.5f && team->res.energy > team->resStorage.energy * 0.3f) need = 1;
			if (need > 0 && requestUnit(armyDefs_[size_t(armyCursor_) % armyDefs_.size()]) == GRANTED) ++armyCursor_;
		}
	}

	// ---- army: battlegroups gather, then attack ----
	for (Group& g : groups_) {
		g.units.erase(std::remove_if(g.units.begin(), g.units.end(), [&](int id) {
			const Unit* u = sim.GetUnit(id);
			return u == nullptr || u->isDead || u->team != team_;
		}), g.units.end());
	}
	groups_.erase(std::remove_if(groups_.begin(), groups_.end(), [](const Group& g) { return g.attacking && g.units.empty(); }), groups_.end());
	scouts_.erase(std::remove_if(scouts_.begin(), scouts_.end(), [&](int id) {
		const Unit* u = sim.GetUnit(id);
		return u == nullptr || u->isDead || u->team != team_;
	}), scouts_.end());
	std::vector<int> reserve;     // army in no group: guards the base
	for (const int id : army) {
		bool taken = std::find(scouts_.begin(), scouts_.end(), id) != scouts_.end();
		for (const Group& g : groups_) if (!taken && std::find(g.units.begin(), g.units.end(), id) != g.units.end()) taken = true;
		if (taken) continue;
		const Unit* u = sim.GetUnit(id);
		if (u->def->id == scoutDef_ && int(scouts_.size()) < now_.scouts) { scouts_.push_back(id); continue; }
		Group* forming = nullptr;
		for (Group& g : groups_) if (!g.attacking) { forming = &g; break; }
		if (forming == nullptr && int(groups_.size()) < now_.battlegroups) {
			Group g;
			g.id = nextGroupId_++;
			groups_.push_back(g);
			forming = &groups_.back();
		}
		if (forming == nullptr) { reserve.push_back(id); continue; }
		forming->units.push_back(id);
		if (int(forming->units.size()) >= now_.unitsPerGroup) {
			forming->attacking = true;
			forming->targetTeam = enemies.empty() ? -1 : enemies[size_t(forming->id) % enemies.size()];
			++stats_.groupsLaunched;
		}
	}
	for (Group& g : groups_) {
		if (g.attacking) {
			if (enemies.empty() || g.units.empty()) continue;
			if (std::find(enemies.begin(), enemies.end(), g.targetTeam) == enemies.end()) g.targetTeam = enemies[size_t(g.id) % enemies.size()];
			const Vec3 lead = sim.GetUnit(g.units.front())->pos;
			// the nearest enemy the group knows of: of its player, else the next player's
			bool found = false;
			Vec3 target;
			const size_t start = size_t(std::find(enemies.begin(), enemies.end(), g.targetTeam) - enemies.begin());
			for (size_t k = 0; k < enemies.size() && !found; ++k) {
				const int et = enemies[(start + k) % enemies.size()];
				float bestD = 0.0f;
				for (const Known& v : visible) {
					if (v.team != et) continue;
					const float d = Dist2(v.pos, lead);
					if (!found || d < bestD) { found = true; bestD = d; target = v.pos; }
				}
				for (const auto& [id, r] : seen_) {
					if (r.team != et) continue;
					const float d = Dist2(r.pos, lead);
					if (!found || d < bestD) { found = true; bestD = d; target = r.pos; }
				}
				if (found) g.targetTeam = et;
			}
			if (!found) {
				// nobody known: the other start, then the metal spots in turn
				target = enemyGuess_;
				if (Dist2(lead, enemyGuess_) < 500.0f * 500.0f && !spots_.empty()) {
					const Spot& s = spots_[size_t((frame / 900 + g.id) % int(spots_.size()))];
					target = Vec3(s.x, 0, s.z);
				}
			}
			if (Dist2(target, g.target) > 160.0f * 160.0f || frame - g.lastOrderFrame >= 900) {
				g.target = target;
				g.lastOrderFrame = frame;
				for (const int id : g.units) {
					if (sim.GiveOrder(id, Command::Fight(target.x, target.y, target.z))) ++stats_.attackOrders;
				}
			}
		} else {
			for (const int id : g.units) reserve.push_back(id);
		}
	}
	// the gathering and the guards: fight what comes near the base, else wait at the gathering point
	{
		bool threat = false;
		Vec3 threatPos;
		float bestD = 0.0f;
		for (const Known& v : visible) {
			const float d = Dist2(v.pos, base_);
			if (d < 1100.0f * 1100.0f && (!threat || d < bestD)) { threat = true; bestD = d; threatPos = v.pos; }
		}
		for (const int id : reserve) {
			const Unit* u = sim.GetUnit(id);
			if (threat) {
				if (u->queue.empty() || u->queue.front().id != CMD_FIGHT || Dist2(u->queue.front().Pos(), threatPos) > 200.0f * 200.0f) {
					sim.GiveOrder(id, Command::Fight(threatPos.x, threatPos.y, threatPos.z));
				}
			} else if (u->queue.empty() && Dist2(u->pos, gather_) > 300.0f * 300.0f) {
				sim.GiveOrder(id, Command::Move(gather_.x, gather_.y, gather_.z));
			}
		}
	}

	// ---- scouting: the other start, then the metal spots nearest it ----
	for (const int id : scouts_) {
		const Unit* u = sim.GetUnit(id);
		if (!u->queue.empty()) continue;
		Vec3 p = enemyGuess_;
		const int n = int(spots_.size()) + 1;
		const int k = scoutCursor_++ % n;
		if (k > 0) {
			// spots ordered by distance from the other start (k-th nearest)
			std::vector<int> order(spots_.size());
			for (size_t i = 0; i < order.size(); ++i) order[i] = int(i);
			std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
				return Dist2(Vec3(spots_[size_t(a)].x, 0, spots_[size_t(a)].z), enemyGuess_) < Dist2(Vec3(spots_[size_t(b)].x, 0, spots_[size_t(b)].z), enemyGuess_);
			});
			const Spot& s = spots_[size_t(order[size_t(k - 1)])];
			p = Vec3(s.x, 0, s.z);
		}
		if (sim.GiveOrder(id, Command::Move(p.x, p.y, p.z))) ++stats_.scoutOrders;
	}

	// ---- builders with nothing to do: finish what is unfinished, else help the factory ----
	for (const int id : idle) {
		const Unit* u = sim.GetUnit(id);
		if (!u->queue.empty()) continue;            // (already assisting)
		int help = -1;
		float bestD = 0.0f;
		for (const int nf : nanoframes) {
			const Unit* f = sim.GetUnit(nf);
			if (f == nullptr || !f->immobile || Dist2(f->pos, base_) > 1500.0f * 1500.0f) continue;
			const float d = Dist2(f->pos, u->pos);
			if (help < 0 || d < bestD) { help = nf; bestD = d; }
		}
		if (help >= 0) sim.GiveOrder(id, Command::Repair(help));
		else if (factoryId >= 0) sim.GiveOrder(id, Command::Guard(factoryId));
	}
	// ---- the factory's rally point ----
	if (factory != nullptr && factory->factory.newUnitCommands.empty()) {
		sim.GiveOrder(factoryId, Command::Move(gather_.x, gather_.y, gather_.z));
	}
}

void FairAI::HashState(StateSink& sink) const {
	sink.Put(int32_t(team_), int32_t(ready_), int32_t(failed_), int32_t(faction_), int32_t(nextGroupId_), int32_t(scoutCursor_), int32_t(armyCursor_));
	sink.Put(base_.x, base_.y, base_.z, enemyGuess_.x, enemyGuess_.z, gather_.x, gather_.z, int32_t(facing_));
	sink.Put(uint64_t(spots_.size()));
	for (const Spot& s : spots_) sink.Put(s.x, s.z, s.worth, s.bx, s.by, s.bz, int32_t(s.hasSite));
	sink.Put(uint64_t(spotTries_.size()));
	for (const auto& [i, t] : spotTries_) sink.Put(int32_t(i), int32_t(t.attempts), int32_t(t.retryFrame));
	sink.Put(uint64_t(groups_.size()));
	for (const Group& g : groups_) {
		sink.Put(int32_t(g.id), int32_t(g.attacking), int32_t(g.targetTeam), int32_t(g.lastOrderFrame), g.target.x, g.target.y, g.target.z, uint64_t(g.units.size()));
		for (const int id : g.units) sink.Put(int32_t(id));
	}
	sink.Put(uint64_t(scouts_.size()));
	for (const int id : scouts_) sink.Put(int32_t(id));
	sink.Put(uint64_t(seen_.size()));
	for (const auto& [id, r] : seen_) sink.Put(int32_t(id), int32_t(r.team), r.pos.x, r.pos.y, r.pos.z);
}

std::string FairAI::Describe() const {
	char buf[256];
	int attacking = 0, members = 0;
	for (const Group& g : groups_) { attacking += g.attacking ? 1 : 0; members += int(g.units.size()); }
	std::snprintf(buf, sizeof buf, "team=%d faction=%s base=(%.0f,%.0f) spots=%d groups=%d attacking=%d members=%d scouts=%d known_structures=%d",
	              team_, faction_ < 0 ? "none" : kFactions[faction_].commander, double(base_.x), double(base_.z), int(spots_.size()),
	              int(groups_.size()), attacking, members, int(scouts_.size()), int(seen_.size()));
	return buf;
}

}  // namespace barsim
