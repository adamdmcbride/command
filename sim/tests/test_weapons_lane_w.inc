// Included by test_core.cpp: SIM-WEAP (lane W) — Recoil's weapon features that BAR's
// definitions never use: EmgCannon, Rifle, Melee's line of fire, sweep fire,
// repulsors (pushed projectiles, reflected beams), flares, hitscan interceptors,
// collideCloaked, and the Lua-side setters' core calls. What they do against Recoil
// is proven with the oracle (docs/SIM_RECOIL_FEATURE_INVENTORY.md, lane W rows);
// these check the native side's own rules and that nothing of it is hashed unused.

namespace lanew {

const char* kDefs = R"({
  "schema": "barsim.defs.v1",
  "moveDefs": [],
  "unitDefs": [
    {"id": 1, "name": "emgbot", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "canAttack": true, "sightDistance": 600},
    {"id": 2, "name": "riflebot", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "canAttack": true, "sightDistance": 600},
    {"id": 3, "name": "sweeper", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "canAttack": true, "sightDistance": 600},
    {"id": 4, "name": "bouncer", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "sightDistance": 600},
    {"id": 5, "name": "gun", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "canAttack": true, "sightDistance": 600},
    {"id": 6, "name": "rocket", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "canAttack": true, "sightDistance": 900},
    {"id": 7, "name": "flarer", "health": 5000, "xsize": 4, "zsize": 4, "mass": 5000},
    {"id": 8, "name": "wall", "health": 1000, "xsize": 4, "zsize": 4, "mass": 5000},
    {"id": 9, "name": "zapint", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "sightDistance": 600},
    {"id": 10, "name": "lancer", "health": 2000, "xsize": 4, "zsize": 4, "mass": 5000, "numWeapons": 1, "canAttack": true, "sightDistance": 600}
  ]
})";
const char* kCombat = R"({
  "schema": "barsim.combatdefs.v1",
  "armorTypes": ["default", "shields"],
  "weaponDefs": [
    {"id": 41, "name": "emg", "type": "EmgCannon", "range": 400, "reload": 1.0, "damages": [50, 0], "damageAreaOfEffect": 8, "edgeEffectiveness": 1,
     "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0, "projectilespeed": 10, "intensity": 0.8, "collisionSize": 0.5, "turret": true,
     "interceptedByShieldType": 1, "onlyTargetCategories": []},
    {"id": 42, "name": "rifle", "type": "Rifle", "range": 400, "reload": 1.0, "damages": [60, 0], "impulseFactor": 0, "craterMult": 0, "turret": true,
     "onlyTargetCategories": []},
    {"id": 43, "name": "sweep", "type": "BeamLaser", "sweepFire": true, "range": 400, "reload": 0.1, "beamtime": 0.1, "beamTTL": 1, "damages": [10, 0],
     "impulseFactor": 0, "craterMult": 0, "turret": true, "onlyTargetCategories": []},
    {"id": 44, "name": "bounce", "type": "Shield", "isShield": true, "range": 10, "shieldRadius": 150, "shieldPower": 1000, "shieldStartingPower": 1000,
     "shieldRepulser": true, "shieldForce": 4, "shieldMaxSpeed": 6, "shieldInterceptType": 1, "damages": [0, 0], "onlyTargetCategories": []},
    {"id": 45, "name": "shell", "type": "Cannon", "range": 400, "reload": 1.0, "damages": [100, 90], "damageAreaOfEffect": 8, "edgeEffectiveness": 1, "explosionSpeed": 1000,
     "impulseFactor": 0, "craterMult": 0, "projectilespeed": 12, "myGravity": 0.12, "heightMod": 0.8, "interceptedByShieldType": 1, "onlyTargetCategories": []},
    {"id": 46, "name": "seeker", "type": "MissileLauncher", "range": 800, "reload": 3.0, "damages": [40, 0], "damageAreaOfEffect": 16, "edgeEffectiveness": 1,
     "explosionSpeed": 1000, "impulseFactor": 0, "craterMult": 0, "projectilespeed": 8, "startvelocity": 4, "weaponAcceleration": 0.5, "turnRate": 0.1,
     "tracks": true, "turret": true, "targetable": 1, "interceptedByShieldType": 1, "onlyTargetCategories": []},
    {"id": 47, "name": "zap", "type": "BeamLaser", "range": 500, "reload": 0.5, "beamtime": 0.1, "beamTTL": 1, "damages": [100, 100], "damageAreaOfEffect": 8,
     "impulseFactor": 0, "craterMult": 0, "turret": true, "interceptor": 1, "coverageRange": 500, "collisionSize": 30, "noAutoTarget": true,
     "onlyTargetCategories": []},
    {"id": 48, "name": "lance", "type": "BeamLaser", "range": 400, "reload": 1.0, "beamtime": 0.1, "beamTTL": 1, "damages": [20, 0], "impulseFactor": 0,
     "craterMult": 0, "turret": true, "interceptedByShieldType": 1, "onlyTargetCategories": []}
  ],
  "units": [
    {"id": 1, "name": "emgbot", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "emg", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 2, "name": "riflebot", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "rifle", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 3, "name": "sweeper", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "sweep", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 4, "name": "bouncer", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"],
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "bounce", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 5, "name": "gun", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "shell", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 6, "name": "rocket", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "seeker", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 7, "name": "flarer", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"],
     "canDropFlare": true, "flareReloadTime": 0, "flareDelay": 0, "flareEfficiency": 1, "flareTime": 60, "flareSalvoSize": 4, "flareSalvoDelay": 0,
     "flareDropVectorX": 0, "flareDropVectorY": 2, "flareDropVectorZ": 0,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0}},
    {"id": 8, "name": "wall", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"],
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0}},
    {"id": 9, "name": "zapint", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"],
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "zap", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]},
    {"id": 10, "name": "lancer", "armorType": 0, "mass": 5000, "power": 100, "modCategories": ["surface"], "canAttack": true,
     "model": {"minx": -8, "miny": 0, "minz": -8, "maxx": 8, "maxy": 30, "maxz": 8, "midx": 0, "midy": 15, "midz": 0},
     "weapons": [{"def": "lance", "slavedTo": 0, "maxAngleDif": -1, "mainDirX": 0, "mainDirY": 0, "mainDirZ": 1, "badTargets": [], "onlyTargets": []}]}
  ],
  "features": []
})";

void Init(Sim& sim) {
	DefTable defs;
	std::string error;
	bool ok = defs.LoadJsonText(kDefs, error);
	ok = ok && defs.LoadCombatDefsJsonText(kCombat, error);
	if (!ok) std::printf("lane W defs: %s\n", error.c_str());
	CHECK(ok);
	CHECK(sim.Init(Map::Flat(256, 256, 10.0f), std::move(defs), error));
	for (const int team : {0, 1}) {
		sim.SetAllyTeam(team, team);
		sim.AddTeam(team);
		for (const char* key : {"es", "ms"}) sim.SetTeamResource(team, key, 1000000.0f);
		sim.SetTeamResource(team, "e", 100000.0f);
		sim.SetTeamResource(team, "m", 100000.0f);
	}
}

Command Attack(int target) {
	Command c;
	c.id = CMD_ATTACK;
	c.PushParam(float(target));
	return c;
}

void TestLaneW() {
	// ---- EmgCannon: a CEmgProjectile flies straight, hits, explodes ----
	{
		Sim sim;
		Init(sim);
		const int bot = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(8, 1, 300.0f, 500.0f, 0);
		CHECK(sim.GiveOrder(bot, Attack(wall)));
		int emg = 0, fired = 0;
		bool straight = true;
		for (int i = 0; i < 60; ++i) {
			sim.Step();
			for (const CombatEvent& ev : sim.TakeCombatEvents()) fired += (ev.type == CombatEvent::WeaponFired && ev.a == bot);
			for (const Projectile& p : sim.Projectiles()) {
				if (p.type != ProjectileType::Emg) continue;
				++emg;
				straight = straight && p.weapon && p.weaponDef == 41 && p.radius == 0.5f && std::fabs(p.speed.Length() - 10.0f) < 0.01f;
			}
		}
		CHECK(fired >= 1 && emg > 0 && straight && sim.GetUnit(wall)->health < 1000.0f);
		CHECK(std::fmod(1000.0f - sim.GetUnit(wall)->health, 50.0f) == 0.0f);
	}

	// ---- Rifle: the ray damages at once, no projectile ----
	{
		Sim sim;
		Init(sim);
		const int bot = sim.CreateUnit(2, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(8, 1, 300.0f, 500.0f, 0);
		CHECK(sim.GiveOrder(bot, Attack(wall)));
		int fired = 0;
		for (int i = 0; i < 40; ++i) {
			sim.Step();
			CHECK(sim.Projectiles().empty());
			for (const CombatEvent& ev : sim.TakeCombatEvents()) fired += (ev.type == CombatEvent::WeaponFired && ev.a == bot);
		}
		CHECK(fired >= 1 && sim.GetUnit(wall)->health == 1000.0f - 60.0f * float(fired));
	}

	// ---- sweep fire: the beam keeps firing while it turns; regular fire waits; hashed only then ----
	{
		Sim sim;
		Init(sim);
		SimTestAccess t{sim};
		const int sweeper = sim.CreateUnit(3, 0, 300.0f, 300.0f, 0);
		const int other = sim.CreateUnit(10, 0, 600.0f, 300.0f, 0);   // (a beam laser that does not sweep)
		const int wall = sim.CreateUnit(8, 1, 300.0f, 500.0f, 0);
		CHECK(t.W(sweeper).sweepFire && !t.W(other).sweepFire && t.W(sweeper).sweepDamageAllies);
		const uint64_t h0 = sim.StateHash();
		t.W(other).sweepStartAngle = 1.0f;      // (not hashed: it does not sweep)
		CHECK(sim.StateHash() == h0);
		t.W(other).sweepStartAngle = 0.0f;
		t.W(sweeper).sweepStartAngle = 1.0f;    // (hashed: it does)
		CHECK(sim.StateHash() != h0);
		t.W(sweeper).sweepStartAngle = 0.0f;
		CHECK(sim.GiveOrder(sweeper, Attack(wall)));
		bool swept = false;
		int beams = 0;
		for (int i = 0; i < 90; ++i) {
			sim.Step();
			swept = swept || t.W(sweeper).sweepFiring;
			for (const CombatEvent& ev : sim.TakeCombatEvents()) beams += (ev.type == CombatEvent::BeamFired && ev.a == sweeper);
		}
		CHECK(swept && beams > 0);
	}

	// ---- a repulsor pushes shells, keeps them while they live, pays a 30th a frame ----
	{
		Sim sim;
		Init(sim);
		SimTestAccess t{sim};
		const int gate = sim.CreateUnit(4, 1, 300.0f, 600.0f, 0);
		const int wall = sim.CreateUnit(8, 1, 300.0f, 560.0f, 0);
		const int gun = sim.CreateUnit(5, 0, 300.0f, 300.0f, 0);
		CHECK(sim.GiveOrder(gun, Attack(wall)));
		bool pushed = false, kept = false;
		int hits = 0;
		for (int i = 0; i < 200; ++i) {
			sim.Step();
			kept = kept || !t.W(gate).shieldRepulsed.empty();
			for (const int id : t.W(gate).shieldRepulsed) {
				bool alive = false;
				for (const Projectile& p : sim.Projectiles()) {
					if (p.id != id) continue;
					alive = true;
					// pushed away from the shield's centre
					pushed = pushed || ((p.pos - t.W(gate).weaponMuzzlePos).Dot(p.speed) > 0.0f);
				}
				CHECK(alive);
			}
			for (const CombatEvent& ev : sim.TakeCombatEvents()) hits += (ev.type == CombatEvent::ShieldHit);
		}
		bool enabled = false;
		float power = 0.0f;
		CHECK(sim.GetUnitShieldState(gate, -1, enabled, power));
		CHECK(kept && pushed && hits == 0 && power < 1000.0f);
		for (int i = 0; i < 300; ++i) sim.Step();
		CHECK(t.W(gate).shieldRepulsed.empty() || !sim.Projectiles().empty());
	}

	// ---- a repulsor reflects a beam: two pieces, the second away from the shield ----
	{
		Sim sim;
		Init(sim);
		sim.CreateUnit(4, 1, 300.0f, 600.0f, 0);
		const int wall = sim.CreateUnit(8, 1, 300.0f, 560.0f, 0);
		const int lancer = sim.CreateUnit(10, 0, 300.0f, 300.0f, 0);
		CHECK(sim.GiveOrder(lancer, Attack(wall)));
		int most = 0;
		for (int i = 0; i < 60; ++i) {
			sim.Step();
			int pieces = 0;
			for (const CombatEvent& ev : sim.TakeCombatEvents()) pieces += (ev.type == CombatEvent::BeamFired && ev.a == lancer);
			most = std::max(most, pieces);
		}
		CHECK(most >= 2 && sim.GetUnit(wall)->health == 1000.0f);
	}

	// ---- flares: the missile's unit drops one, the missile follows it, both forget each other ----
	{
		Sim sim;
		Init(sim);
		SimTestAccess t{sim};
		const int rocket = sim.CreateUnit(6, 0, 300.0f, 300.0f, 0);
		const int flarer = sim.CreateUnit(7, 1, 300.0f, 900.0f, 0);
		const int wall = sim.CreateUnit(8, 0, 900.0f, 900.0f, 0);   // (a unit without flares: none of it hashed)
		CHECK(t.U(flarer).ws.flares && !t.U(wall).ws.flares);
		const uint64_t h0 = sim.StateHash();
		t.U(wall).ws.lastFlareDrop = 7;
		CHECK(sim.StateHash() == h0);
		t.U(wall).ws.lastFlareDrop = 0;
		CHECK(sim.GiveOrder(rocket, Attack(flarer)));
		int flares = 0, missile = -1;
		bool remembered = false, decoyed = false;
		for (int i = 0; i < 200; ++i) {
			sim.Step();
			for (const Projectile& p : sim.Projectiles()) {
				if (p.type == ProjectileType::Flare) { ++flares; CHECK(!p.weapon && !p.checkCol && p.ownerId == flarer); }
				if (p.type == ProjectileType::Missile) {
					missile = p.id;
					decoyed = decoyed || (p.decoyFlareId >= 0 && p.targetUnitId == -1);
				}
			}
			for (const int m : t.U(flarer).ws.incomingMissiles) remembered = remembered || (m == missile && m >= 0);
		}
		CHECK(flares > 0 && remembered && decoyed);
		bool any = false;
		for (const Projectile& p : sim.Projectiles()) any = any || (p.type == ProjectileType::Missile);
		if (!any) for (const int m : t.U(flarer).ws.incomingMissiles) CHECK(m == -1);
	}

	// ---- a hitscan interceptor: a beam takes a missile within its collision size ----
	{
		Sim sim;
		Init(sim);
		const int rocket = sim.CreateUnit(6, 0, 300.0f, 300.0f, 0);
		const int zap = sim.CreateUnit(9, 1, 300.0f, 1000.0f, 0);
		const int wall = sim.CreateUnit(8, 1, 330.0f, 950.0f, 0);
		CHECK(sim.GiveOrder(rocket, Attack(wall)));
		int intercepted = 0;
		for (int i = 0; i < 300; ++i) {
			sim.Step();
			for (const CombatEvent& ev : sim.TakeCombatEvents()) {
				if (ev.type != CombatEvent::ProjectileIntercepted) continue;
				++intercepted;
				CHECK(ev.c == zap && ev.weaponDef == 46);
			}
		}
		CHECK(intercepted >= 1 && sim.GetUnit(wall)->health == 1000.0f);
	}

	// ---- the core calls behind the Lua setters ----
	{
		Sim sim;
		Init(sim);
		const int bot = sim.CreateUnit(2, 0, 300.0f, 300.0f, 0);
		const int wall = sim.CreateUnit(8, 1, 300.0f, 500.0f, 0);
		CHECK(!sim.UnitWeaponFire(bot, 1) && !sim.UnitWeaponFire(wall, 0));
		CHECK(sim.UnitWeaponFire(bot, 0));   // (no target: the ray goes along +z from the muzzle... or nowhere)
		Sim::SpawnProjectileParams params;
		params.pos = Vec3(300.0f, 100.0f, 300.0f);
		params.speed = Vec3(0.0f, 0.0f, 4.0f);
		params.ttl = 40;
		const int missile = sim.SpawnProjectile(46, params);
		const int shell = sim.SpawnProjectile(45, params);
		CHECK(missile >= 0 && shell >= 0);
		const uint64_t h0 = sim.StateHash();
		CHECK(sim.SetProjectileIgnoreTrackingError(missile, true) && !sim.SetProjectileIgnoreTrackingError(shell, true));
		CHECK(sim.StateHash() != h0);
		CHECK(sim.SetProjectileIsIntercepted(shell, true) && !sim.SetProjectileIsIntercepted(-5, true));
	}
}

}  // namespace lanew
