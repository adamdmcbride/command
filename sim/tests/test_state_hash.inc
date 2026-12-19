// Included by test_core.cpp: the state hash (barsim/state_hash.h).
//
// Version 2 must tell apart whatever version 1 did. Both hash what one walk says
// (Sim::StateHash); what is tested is that the new digest depends on every bit of
// every word, that the words stand for the same fields, and that what is kept from
// one hash to the next (pieces, smooth mesh) is never out of date.

namespace statehash {

int gFields = 0, gChanges = 0;
std::vector<std::string> gUnsaid;

struct Hashes {
	uint64_t old, now;
	explicit Hashes(const Sim& s) : old(s.StateHash(STATE_HASH_FNV, true)), now(s.StateHash(STATE_HASH_VERSION, true)) {}
};

// One bit (or value) of a field changed: both versions notice, or neither does.
bool Differs(const Sim& s, const Hashes& before, const char* name) {
	const Hashes after(s);
	++gChanges;
	const bool was = after.old != before.old, is = after.now != before.now;
	if (was != is) {
		++gFailures;
		std::printf("FAIL state hash: %s: version 1 %s the change, version 2 %s\n", name, was ? "sees" : "does not see", is ? "does" : "does not");
	}
	return is;
}

template<typename T> void Plant(const Sim& s, const Hashes& h, T& field, const char* name) {
	static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>);
	++gFields;
	T kept;
	std::memcpy(&kept, &field, sizeof kept);
	bool seen = false;
	if constexpr (std::is_same_v<T, bool>) {
		field = !field;
		seen = Differs(s, h, name);
		field = kept;
	} else {
		for (const size_t bit : {size_t(0), size_t(1), sizeof(T) * 8 - 1}) {
			if (std::is_enum_v<T> && bit > 1) continue;      // (shifted out of what is said of it)
			uint8_t* const bytes = reinterpret_cast<uint8_t*>(&field);
			bytes[bit / 8] = uint8_t(bytes[bit / 8] ^ (1u << (bit % 8)));
			seen = Differs(s, h, name) || seen;
			std::memcpy(&field, &kept, sizeof kept);
		}
	}
	if constexpr (std::is_same_v<T, float>) {
		// every NaN is one; -0 is not 0; the smallest number is not 0; infinity is not a NaN
		const auto with = [&](uint32_t bits) { std::memcpy(&field, &bits, 4); const Hashes x(s); std::memcpy(&field, &kept, 4); return x; };
		const Hashes quiet = with(0x7fc00000u), x86 = with(0xffc00000u), payload = with(0x7fc12345u), signalling = with(0x7f800001u), infinite = with(0x7f800000u);
		CHECK(quiet.now == x86.now && quiet.now == payload.now && quiet.now == signalling.now && quiet.old == x86.old && quiet.old == payload.old);
		CHECK((quiet.now != infinite.now) == (quiet.old != infinite.old));
		const Hashes zero = with(0u), negative = with(0x80000000u), smallest = with(1u);
		CHECK((zero.now != negative.now) == (zero.old != negative.old) && (zero.now != smallest.now) == (zero.old != smallest.old));
	}
	if (!seen) gUnsaid.push_back(name);
}
void Plant(const Sim& s, const Hashes& h, Vec3& v, const char* name) { Plant(s, h, v.x, name); Plant(s, h, v.y, name); Plant(s, h, v.z, name); }
template<typename T, size_t N> void Plant(const Sim& s, const Hashes& h, T (&a)[N], const char* name) { Plant(s, h, a[0], name); }
template<typename T> void Plant(const Sim& s, const Hashes& h, std::vector<T>& v, const char* name) {
	++gFields;
	const std::vector<T> kept = v;
	v.push_back(v.empty() ? T{} : v.back());
	CHECK(Differs(s, h, name));                          // (how many)
	if (std::strcmp(name, "w.shieldQuads") == 0) {          // (of these only how many: they follow from the place)
		v = kept;
		return;
	}
	if constexpr (std::is_same_v<T, int>) {
		v = {3, 4, 5};
		const Hashes three(s);
		v = {4, 3, 5};
		CHECK(Differs(s, three, name));                  // (in which order)
		v = {3, 4, 7};
		CHECK(Differs(s, three, name));
	}
	v = kept;
}
void Plant(const Sim& s, const Hashes& h, CommandQueue& q, const char* name) {
	const CommandQueue kept = q;
	Command c;
	c.id = CMD_MOVE;
	c.numParams = 3;
	q.push_back(c);
	CHECK(Differs(s, h, name));
	c.id = CMD_STOP;
	q.push_back(c);
	const Hashes two(s);
	std::swap(q[q.size() - 1], q[q.size() - 2]);
	CHECK(Differs(s, two, name));
	std::swap(q[q.size() - 1], q[q.size() - 2]);
	Command& last = q.back();
	Plant(s, two, last.id, "command id");
	Plant(s, two, last.options, "command options");
	Plant(s, two, last.tag, "command tag");
	for (int i = 0; i < 3; ++i) Plant(s, two, last.params[i], "command parameter");
	q = kept;
}

void TestSink() {
	// the reference's numbers (state_hash_reference.py)
	const struct { size_t words; uint64_t hash; } reference[] = {
		{0, 0xe1f4ad8826690c5full}, {1, 0xfc6f86b5e105d81dull}, {7, 0x116dbea04141a9fbull}, {8, 0x020b255172085097ull}, {9, 0x6bafde988f0c60ebull},
		{511, 0xf5c760762a39235dull}, {512, 0xf6d32090c04a1edeull}, {513, 0x8d42e6b90ad6bd9dull}, {2000, 0xf2846440e12ed11aull}};
	for (const auto& r : reference) {
		std::vector<uint32_t> words;
		for (size_t i = 0; i < r.words; ++i) words.push_back(uint32_t(i * 2654435761u + 12345u));
		StateSink one, lump, odd;
		for (const uint32_t w : words) one.U32(w);
		lump.Array(words.data(), words.size());
		for (size_t i = 0; i < words.size();) {              // (in pieces of every size)
			const size_t k = std::min(words.size() - i, i % 37 + 1);
			odd.Array(words.data() + i, k);
			i += k;
		}
		const uint64_t h = one.Finish();
		CHECK(h == r.hash && lump.Finish() == h && odd.Finish() == h);
	}
	// every bit of every word, every word's place, the length
	std::vector<uint32_t> words(130);
	for (size_t i = 0; i < words.size(); ++i) words[i] = uint32_t(i % 5 == 0 ? 0 : i * 77);
	const auto digest = [&words](size_t n) { StateSink s; s.Array(words.data(), n); return s.Finish(); };
	std::set<uint64_t> seen{digest(words.size())};
	size_t tried = 1;
	for (size_t i = 0; i < words.size(); ++i) {
		for (int b = 0; b < 32; ++b) {
			words[i] ^= 1u << b;
			seen.insert(digest(words.size()));
			words[i] ^= 1u << b;
			++tried;
		}
		// sign bits of two neighbours, which a plain product of them loses
		if (i + 8 < words.size()) {
			words[i] ^= 0x80000000u; words[i + 8] ^= 0x80000000u;
			seen.insert(digest(words.size()));
			words[i] ^= 0x80000000u; words[i + 8] ^= 0x80000000u;
			++tried;
		}
		for (size_t k = i + 1; k < words.size(); ++k) {
			if (words[i] == words[k]) continue;
			std::swap(words[i], words[k]);
			seen.insert(digest(words.size()));
			std::swap(words[i], words[k]);
			++tried;
		}
	}
	for (size_t n = 0; n < words.size(); ++n) { seen.insert(digest(n)); ++tried; }       // (some end in zeros)
	CHECK(seen.size() == tried);
	// what the ways of saying a thing come to
	{
		StateSink a, b, c;
		a.Put(-1, uint32_t(7), int16_t(-2), true, 1.5f, Vec3(1.0f, -0.0f, 3.0f), uint64_t(0x1122334455667788ull));
		for (const uint32_t w : {0xffffffffu, 7u, 0xfffffffeu, 1u, 0x3fc00000u, 0x3f800000u, 0x80000000u, 0x40400000u, 0x55667788u, 0x11223344u}) b.U32(w);
		c.Bytes("abcde", 5);
		StateSink d;
		d.U32(0x64636261u); d.U32(0x65u);
		CHECK(a.Finish() == b.Finish() && c.Finish() == d.Finish());
		std::vector<float> floats(1000, 2.5f);
		floats[3] = std::numeric_limits<float>::quiet_NaN();
		StateSink e, f, g, i;
		e.Floats(floats.data(), floats.size());
		for (const float v : floats) f.F32(v);
		std::vector<uint16_t> shorts = {1, 2, 3, 4, 5};
		g.MixShorts(shorts.data(), shorts.size());
		for (const uint32_t w : {0x20001u, 0x40003u, 5u}) i.U32(w);
		CHECK(e.Finish() == f.Finish() && g.Finish() == i.Finish());
		const float seven[7] = {1, 2, 3, 4, 5, 6, std::numeric_limits<float>::quiet_NaN()};
		StateSink j, k;
		j.Pose(seven, true);
		for (const float v : seven) k.F32(v);
		k.U32(1);
		CHECK(j.Finish() == k.Finish());
	}
	// version 1 is the FNV-1a there was, byte for byte
	{
		StateSink s(STATE_HASH_FNV), part(STATE_HASH_FNV);
		uint64_t h = FNV_OFFSET;
		const auto bytes = [&h](const void* data, size_t n) { for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull; };
		std::vector<uint32_t> many;
		for (uint32_t i = 0; i < 3000; ++i) many.push_back(i * (i % 3 == 0 ? 1u : 1000003u));
		for (const uint32_t w : many) s.U32(w);
		bytes(many.data(), many.size() * 4);
		s.Bytes("ab", 2); bytes("ab", 2);
		s.Byte(9); { const uint8_t nine = 9; bytes(&nine, 1); }
		s.Text("xyz"); { const uint32_t n = 3; bytes(&n, 4); bytes("xyz", 3); }
		s.Count(77);                                     // (version 1 says no lengths it never said)
		uint64_t p = FNV_OFFSET;
		for (const uint64_t v : {5ull, 4000000000ull, 65535ull}) p = (p ^ v) * 1099511628211ull;
		s.Part([](StateSink& sink) { sink.Mix(5u, 4000000000u); const uint16_t last = 65535; sink.MixShorts(&last, 1); });
		bytes(&p, 8);
		CHECK(s.Finish() == h);
	}
	// things without an order
	{
		const auto pairs = [](std::vector<std::pair<int, int>> v) { StateSink s; for (const auto& p : v) s.AddPair(p.first, p.second); s.Added(); return s.Finish(); };
		const uint64_t h = pairs({{1, 2}, {3, 4}, {5, 6}});
		CHECK(pairs({{5, 6}, {1, 2}, {3, 4}}) == h && pairs({{1, 2}, {3, 4}}) != h && pairs({{2, 1}, {3, 4}, {5, 6}}) != h);
		CHECK(pairs({{1, 4}, {3, 2}, {5, 6}}) != h && pairs({{1, 2}, {1, 2}}) != pairs({{3, 4}, {3, 4}}) && pairs({{1, 2}, {1, 2}}) != pairs({}));
	}
}

void TestFields() {
	Sim sim;
	InitWeaponSim(sim);
	SimTestAccess t{sim};
	const int id = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
	sim.CreateUnit(3, 1, 300.0f, 500.0f, 0);
	LosConfig config;
	config.losMipLevel = 3; config.airMipLevel = 4; config.radarMipLevel = 3;
	config.numAllyTeams = 2;
	CHECK(sim.EnableLos(config));
	StepFrames(sim, 40);
	Unit& u = t.U(id);
	CHECK(!u.weapons.empty());
	Weapon& w = u.weapons[0];
	// what is said only of some: of this unit all of it
	u.isAir = true;
	u.scriptMoveCtrl = true;
	u.builder.restoring = true;
	static const ScriptedArm arm;
	u.builder.arm = &arm;
	const_cast<UnitDef*>(u.def)->isFactory = true;
	u.cs.modelBoundsSet = u.cs.pieceVolsSet = true;
	u.cs.pieceVols.resize(2);
	u.expDamages.resize(1);
	u.tr.transported.resize(1);
	u.dc.active = true;                      // (direct control: hashed only while a unit is driven, FP-2)
	u.dc.jump.active = true;                 // (a leap and the sprint's wait: hashed only while under way, FP-6/7)
	sim.SetEngineVersion(Sim::kEngineMaster);   // (UPSTREAM-SYNC: fields hashed only from a later Recoil version)
	u.eco.metalAreaOfControl.resize(1);
	if (t.AllProjectiles().empty()) t.AllProjectiles().emplace_back();
	Projectile& p = t.AllProjectiles()[0];
	p.weapon = true;
	p.numSparks = 2;
	// SIM-WEAP's, said only when used: a flare's, a decoyed missile's, a sweeping
	// weapon's, a unit with flares'
	p.type = ProjectileType::Flare;
	p.decoyFlareId = 1;
	w.sweepFire = true;
	u.ws.flares = true;
	t.Waiting().emplace_back();
	WaitingDamage& wd = t.Waiting()[0];
	t.Explosions().emplace_back();
	MapDamageExplo& ex = t.Explosions().back();
	Team& team = t.Teams()[0];
	EnvResourceState& env = t.Wind();

	const Hashes h(sim);
	gFields = gChanges = 0;
	gUnsaid.clear();
#define HASHED_UNIT(field) Plant(sim, h, field, #field);
#define HASHED_PROJECTILE(field) Plant(sim, h, field, #field);
#define HASHED_WAITING(field) Plant(sim, h, field, #field);
#define HASHED_EXPLOSION(field) Plant(sim, h, field, #field);
#define HASHED_TEAM(field) Plant(sim, h, field, #field);
#define HASHED_WIND(field) Plant(sim, h, field, #field);
#define HASHED_FEATURE(field)
#define HASHED_WEAPON(field) { const bool shield = std::strstr(#field, "w.shield") != nullptr; const WeaponType type = w.type; \
	if (shield) w.type = WeaponType::Shield; const Hashes hw(sim); Plant(sim, hw, field, #field); w.type = type; }
#include "state_hash_fields.inc"
#undef HASHED_FEATURE
	for (float& d : u.expDamages[0].damages) Plant(sim, h, d, "damage");
	Plant(sim, h, p.sparkTtl[1], "spark");
	Plant(sim, h, u.queue, "queue");
	Plant(sim, h, u.factory.newUnitCommands, "new units' orders");
	Plant(sim, h, t.MoveOrder(), "move order");
	for (int& li : u.los.los) Plant(sim, h, li, "sight instance");
	CHECK(u.los.losStatus.size() == 2);
	for (uint8_t& v : u.los.losStatus) Plant(sim, h, v, "los status");
	for (uint8_t& v : u.los.posErrorBit) Plant(sim, h, v, "position error bit");
	{
		std::vector<int>& active = t.Active();           // (the units, in which order)
		const Hashes before(sim);
		std::swap(active[0], active[1]);
		CHECK(Differs(sim, before, "unit order"));
		std::swap(active[0], active[1]);
	}
	{
		const uint64_t seed = t.Rng().seed, steps = t.Rng().steps;
		t.Rng().seed ^= 1ull << 63; CHECK(Differs(sim, h, "seed")); t.Rng().seed = seed;
		t.Rng().steps ^= 1; CHECK(Differs(sim, h, "steps")); t.Rng().steps = steps;
		t.Rng().gen.val ^= 1ull << 40; CHECK(Differs(sim, h, "generator"));  t.Rng().gen.val ^= 1ull << 40;
	}
	CHECK(gUnsaid.empty());
	for (const std::string& name : gUnsaid) std::printf("  never in the hash: %s\n", name.c_str());
	{ const Hashes again(sim); CHECK(again.old == h.old && again.now == h.now); }
	const int units = gFields;

	// features
	Sim ground;
	std::string error;
	CHECK(ground.Init(Map::Flat(64, 64, 10.0f), LoadTestDefs(), error));
	SimTestAccess g{ground};
	const int feature = ground.CreateFeature(1, 200.0f, 200.0f);
	CHECK(feature >= 0);
	Feature& ft = g.F(feature);
	ft.ownMetal = 1.0f;
	const Hashes hf(ground);
#undef HASHED_UNIT
#undef HASHED_WEAPON
#undef HASHED_PROJECTILE
#undef HASHED_WAITING
#undef HASHED_EXPLOSION
#undef HASHED_TEAM
#undef HASHED_WIND
#define HASHED_UNIT(field)
#define HASHED_WEAPON(field)
#define HASHED_PROJECTILE(field)
#define HASHED_WAITING(field)
#define HASHED_EXPLOSION(field)
#define HASHED_TEAM(field)
#define HASHED_WIND(field)
#define HASHED_FEATURE(field) Plant(ground, hf, field, #field);
#include "state_hash_fields.inc"
	CHECK(gUnsaid.empty());
	for (const std::string& name : gUnsaid) std::printf("  never in the hash: %s\n", name.c_str());
	{ const Hashes again(ground); CHECK(again.old == hf.old && again.now == hf.now); }
	CHECK(units > 700 && gFields > units + 40);
	std::printf("state hash: %d fields, %d changes planted\n", gFields, gChanges);
}

void TestKept() {
	// the pieces' digest: every way of setting one, whole numbers apart or a bit
	ModelDef def;
	def.name = "m";
	for (int i = 0; i < 3; ++i) {
		ModelPieceDef piece;
		piece.name = "p" + std::to_string(i);
		piece.parent = i - 1;
		def.pieces.push_back(piece);
	}
	std::string error;
	CHECK(def.Finish(error));
	LocalModel m;
	m.SetModel(&def);
	const auto kept = [&m]() { StateSink s(STATE_HASH_VERSION, false); const uint64_t d = m.PoseDigest(s); return d; };
	const auto fresh = [&m]() { LocalModel copy; copy = m; StateSink s(STATE_HASH_VERSION, true); return copy.PoseDigest(s); };
	uint64_t last = kept();
	const auto changed = [&](bool should) { const uint64_t f = fresh(), k = kept(); const bool ok = k == f && (k != last) == should; last = k; return ok; };
	CHECK(changed(false));
	m.SetPosition(2, Vec3(0.0f, 0.0f, 1.0f)); CHECK(changed(true));
	m.SetPosition(2, Vec3(0.0f, -0.0f, 1.0f)); CHECK(changed(true));      // (no change to the transforms)
	m.SetRotation(1, Vec3(0.0f, 1e-40f, 0.0f)); CHECK(changed(true));
	m.SetRotation(1, Vec3(-0.0f, 1e-40f, 0.0f)); CHECK(changed(true));
	m.SetScaling(0, 2.0f); CHECK(changed(true));
	m.SetVisible(1, false); CHECK(changed(true));
	m.SetVisible(1, false); CHECK(changed(false));
	m.GetModelSpaceTransform(2); CHECK(changed(false));
	{ const LocalModel moved = std::move(m); m = moved; CHECK(changed(false)); }
	m.SetModel(&def); CHECK(changed(true));
	// a piece set some other way: the kept digest is wrong, and a fresh hash says so
	m.pieces[1].rot.y = 0.5f;
	CHECK(kept() == last);
	StateSink s(STATE_HASH_VERSION, true);
	const uint64_t healed = m.PoseDigest(s);
	CHECK(s.Faults() == 1 && healed != last && kept() == healed);

	// the smooth mesh
	Sim sim;
	CHECK(sim.Init(Map::Flat(64, 64, 10.0f), LoadTestDefs(), error));
	SimTestAccess t{sim};
	StepFrames(sim, 1);
	CHECK(sim.StateHash() == sim.StateHash(STATE_HASH_VERSION, true) && sim.StateHashFaults() == 0);
}

// A change shows in its own section and no other; the ring holds the last hashes.
void TestSections() {
	Sim sim;
	InitWeaponSim(sim);
	SimTestAccess t{sim};
	const int id = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
	sim.CreateUnit(3, 1, 300.0f, 500.0f, 0);
	t.AllProjectiles().emplace_back();
	StepFrames(sim, 5);
	if (t.AllProjectiles().empty()) t.AllProjectiles().emplace_back();
	const auto sections = [&sim]() { sim.StateHash(); return sim.StateHashHistory().front(); };
	const HashSections before = sections();
	const auto only = [&](HashSection which) {
		const HashSections now = sections();
		bool ok = now.hash != before.hash;
		for (size_t i = 0; i < HASH_SECTIONS; ++i) ok = ok && (now.digests[i] != before.digests[i]) == (i == size_t(which));
		return ok;
	};
	Unit& u = t.U(id);
	u.health += 1.0f; CHECK(only(HashSection::Units)); u.health -= 1.0f;
	t.Rng().steps ^= 1; CHECK(only(HashSection::Random)); t.Rng().steps ^= 1;
	t.Teams()[0].res.metal += 1.0f; CHECK(only(HashSection::Economy)); t.Teams()[0].res.metal -= 1.0f;
	t.AllProjectiles()[0].age ^= 1; CHECK(only(HashSection::Projectiles)); t.AllProjectiles()[0].age ^= 1;
	u.cs.restTime ^= 1; CHECK(only(HashSection::Combat)); u.cs.restTime ^= 1;
	CHECK(sections().hash == before.hash && sim.StateHashHistory().size() == 1);      // (one frame, however often)
	for (int i = 0; i < 20; ++i) { sim.Step(); sim.StateHash(); }
	const std::vector<HashSections> rows = sim.StateHashHistory();
	CHECK(rows.size() == Sim::STATE_HASH_RING && rows[0].hash == sim.StateHash());
	for (size_t i = 1; i < rows.size(); ++i) CHECK(rows[i].frame == rows[i - 1].frame - 1);
	sim.StateHash(STATE_HASH_FNV);                                                     // (leaves nothing)
	CHECK(sim.StateHashHistory()[0].hash == rows[0].hash);
	const std::string report = sim.StateHashReport();
	CHECK(report.find("projectiles ") != std::string::npos && std::count(report.begin(), report.end(), '\n') == 16);
}

// Each unit's digest and its parts' (R-0412 item 18): a change shows in its unit and its part
// alone; asking leaves the hash and its ring as they were; two runs give the same report.
void TestUnitDigests() {
	const auto make = [](Sim& sim) {
		InitWeaponSim(sim);
		const int a = sim.CreateUnit(1, 0, 300.0f, 300.0f, 0);
		sim.CreateUnit(3, 1, 300.0f, 500.0f, 0);
		StepFrames(sim, 30);
		return a;
	};
	Sim sim, twin;
	const int id = make(sim);
	make(twin);
	SimTestAccess t{sim};
	const uint64_t hash = sim.StateHash();
	const std::vector<Sim::UnitDigest> before = sim.UnitDigests();
	CHECK(sim.StateHash() == hash && sim.StateHashHistory().size() == 1 && sim.StateHashHistory()[0].hash == hash);
	CHECK(before.size() == 2 && before[0].parts.size() == 8);
	for (const Sim::UnitDigest& row : before) CHECK(row.digest != 0 && !row.def.empty());
	CHECK(before[0].digest != before[1].digest);
	CHECK(sim.UnitReport() == twin.UnitReport());
	const auto only = [&](const char* part) {
		const std::vector<Sim::UnitDigest> now = sim.UnitDigests();
		int units = 0, parts = 0;
		bool named = false;
		for (size_t i = 0; i < now.size(); ++i) {
			if (now[i].digest == before[i].digest) continue;
			++units;
			if (now[i].id != id) return false;
			for (size_t k = 0; k < now[i].parts.size(); ++k) {
				if (now[i].parts[k].second == before[i].parts[k].second) continue;
				++parts;
				named = std::strcmp(now[i].parts[k].first, part) == 0;
			}
		}
		return units == 1 && parts == 1 && named;
	};
	Unit& u = t.U(id);
	{ const float v = u.health; u.health += 1.0f; CHECK(only("body")); u.health = v; }
	{ const float v = u.mover.goalPos.x; u.mover.goalPos.x += 1.0f; CHECK(only("mover")); u.mover.goalPos.x = v; }
	u.builder.curBuild ^= 1; CHECK(only("construction")); u.builder.curBuild ^= 1;
	u.cai.buildRetries ^= 1; CHECK(only("command ai")); u.cai.buildRetries ^= 1;
	{ const float v = u.weapons[0].errorVector.x; u.weapons[0].errorVector.x += 1.0f; CHECK(only("weapons")); u.weapons[0].errorVector.x = v; }
	{ const float v = u.oldSlowUpdatePos.x; u.oldSlowUpdatePos.x += 1.0f; CHECK(only("factory and blocking")); u.oldSlowUpdatePos.x = v; }
	CHECK(sim.StateHash() == hash);
	const std::string report = sim.UnitReport();
	CHECK(std::count(report.begin(), report.end(), '\n') == 3 && report.find(" | mover ") != std::string::npos);
}

}  // namespace statehash

void TestStateHash() {
	statehash::TestSink();
	statehash::TestFields();
	statehash::TestKept();
	statehash::TestSections();
	statehash::TestUnitDigests();
}
