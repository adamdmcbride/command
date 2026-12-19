// Command native simulation core (GPL v2 or later). See view_stream.h.
#include "commandsim/view_stream.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "commandsim/sim.h"

namespace commandsim {

using lockstep::ByteReader;
using lockstep::Bytes;
using lockstep::ByteWriter;

namespace {

constexpr uint8_t kVersion = 1;
constexpr size_t kMaxUnits = 32768;
constexpr size_t kMaxShots = 16384;
constexpr int32_t kMaxPlace = 1 << 22;       // 1/8 elmo: 524,288 elmos, far off any map
constexpr int32_t kMaxSpeed = 1 << 18;       // 1/128
constexpr int32_t kMaxDef = 1 << 20;

enum : uint8_t { F_XZ = 1, F_Y = 2, F_VXZ = 4, F_VY = 8, F_HEADING = 16, F_HEALTH = 32, F_BUILD = 64, F_FLAGS = 128, F_MOTION = 15 };

uint32_t Zig(int32_t v) { return (uint32_t(v) << 1) ^ uint32_t(v >> 31); }
int32_t Zag(uint32_t v) { return int32_t(v >> 1) ^ -int32_t(v & 1); }

int32_t Place(float v) {
	if (!(v == v)) return 0;
	return int32_t(std::lround(Clamp(v * 8.0f, -float(kMaxPlace), float(kMaxPlace))));
}
int32_t Speed(float v) {
	if (!(v == v)) return 0;
	return int32_t(std::lround(Clamp(v * 128.0f, -float(kMaxSpeed), float(kMaxSpeed))));
}
uint8_t Turn(int16_t heading) { return uint8_t((uint32_t(uint16_t(heading)) + 128u) >> 8); }
int TurnError(uint8_t a, uint8_t b) { return std::abs(int(int8_t(uint8_t(a - b)))); }

ViewCarried CarriedOf(const ViewUnit& v, int frame) {
	ViewCarried c;
	c.def = v.def;
	c.team = v.team;
	c.sight = v.sight;
	c.frame = frame;
	c.x = Place(v.x); c.y = Place(v.y); c.z = Place(v.z);
	c.vx = Speed(v.vx); c.vz = Speed(v.vz);
	// (who stands on the ground is drawn on it: the client has the ground)
	c.vy = (v.flags & VIEW_ON_GROUND) ? 0 : Speed(v.vy);
	c.heading = Turn(v.heading);
	c.aim = Turn(v.aim);
	c.health = uint8_t(v.health >> 8);
	c.build = uint8_t(v.build >> 8);
	c.flags = v.flags;
	return c;
}

int32_t ShotY(const ViewCarriedShot& s, int f) {
	const int64_t dt = f - s.frame;
	return int32_t(s.y + (s.vy * dt) / 16 + (int64_t(s.g) * dt * (dt + 1) / 2) / 512);
}

void PutFull(ByteWriter& w, const ViewCarried& c) {
	w.Varint(uint32_t(c.def + 1));
	w.U8(uint8_t(c.team + 1));
	w.U8(c.sight);
	w.Varint(Zig(c.x)); w.Varint(Zig(c.y)); w.Varint(Zig(c.z));
	if (c.sight != VIEW_LOS) return;
	w.Varint(Zig(c.vx)); w.Varint(Zig(c.vy)); w.Varint(Zig(c.vz));
	w.U8(c.heading); w.U8(c.aim); w.U8(c.health); w.U8(c.build);
	w.Varint(c.flags);
}

bool PlaceOk(int64_t v) { return v >= -kMaxPlace && v <= kMaxPlace; }
bool SpeedOk(int64_t v) { return v >= -kMaxSpeed && v <= kMaxSpeed; }

}  // namespace

// ---- the server ---------------------------------------------------------------

void ViewServer::Reset(int allyTeam, const ViewStreamConfig& config) {
	allyTeam_ = allyTeam;
	config_ = config;
	nextHandle_ = 1;
	serial_ = 0;
	lastFrame_ = -1;
	sent_.clear();
	handleOf_.clear();
	shots_.clear();
}

int ViewServer::HandleToUnit(uint32_t handle) const {
	const auto it = sent_.find(handle);
	return it == sent_.end() ? -1 : it->second.unit;
}

bool ViewServer::Frame(const Sim& sim, Bytes& body) {
	const int frame = sim.Frame();
	if (frame < 0) return false;
	if (lastFrame_ >= 0 && frame - lastFrame_ < config_.everyFrames) return false;
	lastFrame_ = frame;
	++serial_;

	struct Update { uint32_t handle; float score; uint8_t mask; ViewCarried now; };
	std::vector<Update> updates;
	std::vector<uint32_t> gone, fresh;
	const float near2 = focus_.nearRange * focus_.nearRange;

	ViewUnit row;
	for (const int id : sim.ActiveUnits()) {
		if (!ViewOfUnit(sim, id, allyTeam_, row)) continue;
		const ViewCarried now = CarriedOf(row, frame);
		const auto known = handleOf_.find(id);
		Sent* s = nullptr;
		if (known != handleOf_.end()) {
			s = &sent_.at(known->second);
			// seen in another way, or as something else: another sighting
			if (s->c.sight != now.sight || s->c.def != now.def || s->c.team != now.team) s = nullptr;
		}
		if (s == nullptr) {
			const uint32_t handle = nextHandle_++;      // (a sighting before this one is not marked, and goes below)
			handleOf_[id] = handle;
			Sent& n = sent_[handle];
			n.c = now;
			n.unit = id;
			n.serial = serial_;
			fresh.push_back(handle);
			continue;
		}
		s->serial = serial_;
		const ViewCarried& c = s->c;
		const float dx = row.x - focus_.x, dz = row.z - focus_.z;
		const bool nearBy = dx * dx + dz * dz <= near2;
		const int limit = nearBy ? config_.nearError : config_.farError;
		const int px = c.At(c.x, c.vx, frame), py = c.At(c.y, c.vy, frame), pz = c.At(c.z, c.vz, frame);
		const int err = std::max(std::abs(now.x - px), std::abs(now.z - pz));
		const bool ground = (now.flags & VIEW_ON_GROUND) != 0 && (c.flags & VIEW_ON_GROUND) != 0;
		const int errY = ground ? 0 : std::abs(now.y - py);
		const int turn = TurnError(now.heading, c.heading), aim = TurnError(now.aim, c.aim);
		const bool stopped = now.vx == 0 && now.vz == 0 && (c.vx != 0 || c.vz != 0);
		uint8_t mask = 0;
		float score = 0.0f;
		if (err > limit || errY > limit || stopped) {
			if (now.x != px || now.z != pz) mask |= F_XZ;
			if (now.vx != c.vx || now.vz != c.vz) mask |= F_VXZ;
			if (!ground && now.y != py) mask |= F_Y;
			if (now.vy != c.vy) mask |= F_VY;
			score += float(std::max(err, errY)) / float(limit) + (stopped ? 1.0f : 0.0f);
		}
		if (turn > (nearBy ? 3 : 12) || aim > (nearBy ? 8 : 24)) { mask |= F_HEADING; score += float(turn) / 12.0f + float(aim) / 48.0f; }
		if (now.health != c.health) { mask |= F_HEALTH; score += 0.2f; }
		if (now.build != c.build) { mask |= F_BUILD; score += 0.2f; }
		if (now.flags != c.flags) { mask |= F_FLAGS; score += 2.0f; }
		if (mask == 0) continue;
		// (what is sent anyway takes the cheap rest along)
		if ((mask & F_MOTION) != 0 && (turn > 0 || aim > 0)) mask |= F_HEADING;
		updates.push_back({known->second, score * (nearBy ? 1.0f : 0.35f), mask, now});
	}
	for (auto it = sent_.begin(); it != sent_.end();) {
		if (it->second.serial == serial_) { ++it; continue; }
		gone.push_back(it->first);
		const auto h = handleOf_.find(it->second.unit);
		if (h != handleOf_.end() && h->second == it->first) handleOf_.erase(h);
		it = sent_.erase(it);
	}

	ByteWriter w;
	w.U8(kVersion);
	w.Varint(uint32_t(frame));
	const auto putHandles = [&w](uint32_t handle, uint32_t& last) { w.Varint(handle - last); last = handle; };
	uint32_t last = 0;
	w.Varint(uint32_t(gone.size()));
	for (const uint32_t h : gone) putHandles(h, last);
	last = 0;
	w.Varint(uint32_t(fresh.size()));
	for (const uint32_t h : fresh) { putHandles(h, last); PutFull(w, sent_.at(h).c); }

	// projectiles: what came into view (as many as may), what is over, what
	// flies otherwise than it was sent
	projectiles_.clear();
	ViewProjectiles(sim, allyTeam_, projectiles_);
	ByteWriter shotsNew, shotsMoved, beams;
	std::vector<uint32_t> shotsGone;
	uint32_t newShots = 0, moved = 0, numBeams = 0, lastNew = 0;
	std::vector<std::pair<uint32_t, const ViewProjectile*>> strayed;
	for (const ViewProjectile& p : projectiles_) {
		if (p.beam != 0) {
			if (numBeams >= uint32_t(config_.shotsPerMessage)) continue;
			++numBeams;
			beams.Varint(uint32_t(p.weapon + 1));
			beams.U8(uint8_t(p.team + 1));
			const int32_t x = Place(p.x), y = Place(p.y), z = Place(p.z);
			beams.Varint(Zig(x)); beams.Varint(Zig(y)); beams.Varint(Zig(z));
			beams.Varint(Zig(Place(p.tx) - x)); beams.Varint(Zig(Place(p.ty) - y)); beams.Varint(Zig(Place(p.tz) - z));
			continue;
		}
		const auto it = shots_.find(p.id);
		if (it == shots_.end()) {
			if (newShots >= uint32_t(config_.shotsPerMessage)) continue;
			SentShot s;
			s.handle = nextHandle_++;
			s.serial = serial_;
			s.c.weapon = p.weapon; s.c.team = p.team; s.c.frame = frame;
			s.c.x = Place(p.x); s.c.y = Place(p.y); s.c.z = Place(p.z);
			s.c.vx = Speed(p.vx); s.c.vy = Speed(p.vy); s.c.vz = Speed(p.vz);
			s.c.g = int32_t(std::lround(Clamp(p.gravity, -8.0f, 8.0f) * 4096.0f));
			shots_[p.id] = s;
			++newShots;
			shotsNew.Varint(s.handle - lastNew);
			lastNew = s.handle;
			shotsNew.Varint(uint32_t(p.weapon + 1));
			shotsNew.U8(uint8_t(p.team + 1));
			for (const int32_t v : {s.c.x, s.c.y, s.c.z, s.c.vx, s.c.vy, s.c.vz, s.c.g}) shotsNew.Varint(Zig(v));
			continue;
		}
		SentShot& s = it->second;
		s.serial = serial_;
		const int64_t dt = frame - s.c.frame;
		const int ex = std::abs(Place(p.x) - int32_t(s.c.x + s.c.vx * dt / 16)), ez = std::abs(Place(p.z) - int32_t(s.c.z + s.c.vz * dt / 16));
		const int ey = std::abs(Place(p.y) - ShotY(s.c, frame));
		if (std::max(std::max(ex, ez), ey) > 128) strayed.emplace_back(s.handle, &p);
	}
	for (auto it = shots_.begin(); it != shots_.end();) {
		if (it->second.serial == serial_) { ++it; continue; }
		shotsGone.push_back(it->second.handle);
		it = shots_.erase(it);
	}
	std::sort(shotsGone.begin(), shotsGone.end());
	std::sort(strayed.begin(), strayed.end());
	last = 0;
	for (const auto& [handle, p] : strayed) {
		if (moved >= uint32_t(config_.shotsPerMessage)) break;
		SentShot& s = shots_.at(p->id);
		s.c.frame = frame;
		s.c.x = Place(p->x); s.c.y = Place(p->y); s.c.z = Place(p->z);
		s.c.vx = Speed(p->vx); s.c.vy = Speed(p->vy); s.c.vz = Speed(p->vz);
		shotsMoved.Varint(handle - last);
		last = handle;
		for (const int32_t v : {s.c.x, s.c.y, s.c.z, s.c.vx, s.c.vy, s.c.vz}) shotsMoved.Varint(Zig(v));
		++moved;
	}
	last = 0;
	w.Varint(uint32_t(shotsGone.size()));
	for (const uint32_t h : shotsGone) putHandles(h, last);
	w.Varint(newShots);
	w.Raw(shotsNew.out.data(), shotsNew.out.size());
	w.Varint(moved);
	w.Raw(shotsMoved.out.data(), shotsMoved.out.size());
	w.Varint(numBeams);
	w.Raw(beams.out.data(), beams.out.size());

	// the units' updates, the worst first, as long as there is room
	std::sort(updates.begin(), updates.end(), [](const Update& a, const Update& b) { return a.score != b.score ? a.score > b.score : a.handle < b.handle; });
	std::vector<std::pair<uint32_t, Bytes>> chosen;
	size_t used = w.out.size();
	waiting_ = 0;
	for (const Update& u : updates) {
		Sent& s = sent_.at(u.handle);
		ViewCarried next = s.c;
		ByteWriter e;
		e.U8(u.mask);
		if (u.mask & F_MOTION) {
			next.x = s.c.At(s.c.x, s.c.vx, frame); next.y = s.c.At(s.c.y, s.c.vy, frame); next.z = s.c.At(s.c.z, s.c.vz, frame);
			next.frame = frame;
		}
		if (u.mask & F_XZ) { e.Varint(Zig(u.now.x - next.x)); e.Varint(Zig(u.now.z - next.z)); next.x = u.now.x; next.z = u.now.z; }
		if (u.mask & F_Y) { e.Varint(Zig(u.now.y - next.y)); next.y = u.now.y; }
		if (u.mask & F_VXZ) { e.Varint(Zig(u.now.vx)); e.Varint(Zig(u.now.vz)); next.vx = u.now.vx; next.vz = u.now.vz; }
		if (u.mask & F_VY) { e.Varint(Zig(u.now.vy)); next.vy = u.now.vy; }
		if (u.mask & F_HEADING) { e.U8(u.now.heading); e.U8(u.now.aim); next.heading = u.now.heading; next.aim = u.now.aim; }
		if (u.mask & F_HEALTH) { e.U8(u.now.health); next.health = u.now.health; }
		if (u.mask & F_BUILD) { e.U8(u.now.build); next.build = u.now.build; }
		if (u.mask & F_FLAGS) { e.Varint(u.now.flags); next.flags = u.now.flags; }
		if (used + e.out.size() + 5 > config_.bytesPerMessage) { ++waiting_; continue; }
		used += e.out.size() + 2;
		s.c = next;
		chosen.emplace_back(u.handle, std::move(e.out));
	}
	std::sort(chosen.begin(), chosen.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
	w.Varint(uint32_t(chosen.size()));
	last = 0;
	for (const auto& [handle, bytes] : chosen) { putHandles(handle, last); w.Raw(bytes.data(), bytes.size()); }
	body.swap(w.out);
	return true;
}

// ---- the client ---------------------------------------------------------------

void ViewClient::Reset() {
	frame_ = -1;
	failed_ = false;
	units_.clear();
	shots_.clear();
	beams_.clear();
	gone_.clear();
}

bool ViewClient::Apply(const uint8_t* data, size_t size) {
	if (failed_) return false;
	const auto fail = [this] { failed_ = true; return false; };
	ByteReader r(data, size);
	if (r.U8() != kVersion) return fail();
	const uint32_t f = r.Varint();
	if (!r.Ok() || f > uint32_t(lockstep::MAX_FRAME) || int(f) <= frame_) return fail();
	const int frame = int(f);

	// strictly ascending; 0 is no handle
	const auto handle = [&r](uint32_t& last) {
		const uint32_t d = r.Varint();
		if (d == 0 || d > 0xffffffffu - last) { r.Fail(); return uint32_t(0); }
		return last += d;
	};
	const auto place = [&r](int64_t base) {
		const int64_t v = base + Zag(r.Varint());
		if (!PlaceOk(v)) { r.Fail(); return int32_t(0); }
		return int32_t(v);
	};
	const auto speed = [&r]() {
		const int32_t v = Zag(r.Varint());
		if (!SpeedOk(v)) { r.Fail(); return int32_t(0); }
		return v;
	};
	const auto def = [&r]() {
		const uint32_t v = r.Varint();
		if (v > uint32_t(kMaxDef)) { r.Fail(); return int32_t(-1); }
		return int32_t(v) - 1;
	};
	const auto carriedOn = [frame, &r](int32_t p, int32_t v, int since) {
		const int64_t at = p + (int64_t(v) * (frame - since)) / 16;
		if (!PlaceOk(at)) { r.Fail(); return int32_t(0); }
		return int32_t(at);
	};

	uint32_t last = 0;
	for (uint32_t n = r.Count(kMaxUnits, 1); n > 0 && r.Ok(); --n) {
		const uint32_t h = handle(last);
		if (!r.Ok() || units_.erase(h) == 0) return fail();
		gone_.push_back(int32_t(h));
	}
	last = 0;
	for (uint32_t n = r.Count(kMaxUnits, 7); n > 0 && r.Ok(); --n) {
		const uint32_t h = handle(last);
		if (!r.Ok() || units_.size() >= kMaxUnits || h > 0x7fffffffu) return fail();
		ViewCarried c;
		c.frame = frame;
		c.def = def();
		c.team = int16_t(int(r.U8()) - 1);
		c.sight = r.U8();
		if (c.sight < VIEW_LOS || c.sight > VIEW_RADAR_TYPED) return fail();
		c.x = place(0); c.y = place(0); c.z = place(0);
		if (c.sight == VIEW_LOS) {
			c.vx = speed(); c.vy = speed(); c.vz = speed();
			c.heading = r.U8(); c.aim = r.U8(); c.health = r.U8(); c.build = r.U8();
			const uint32_t flags = r.Varint();
			if (flags > 0xffff) return fail();
			c.flags = uint16_t(flags);
		}
		if (!r.Ok() || !units_.emplace(h, c).second) return fail();
	}
	last = 0;
	for (uint32_t n = r.Count(kMaxShots, 1); n > 0 && r.Ok(); --n) {
		const uint32_t h = handle(last);
		if (!r.Ok() || shots_.erase(h) == 0) return fail();
	}
	last = 0;
	for (uint32_t n = r.Count(kMaxShots, 10); n > 0 && r.Ok(); --n) {
		const uint32_t h = handle(last);
		if (!r.Ok() || shots_.size() >= kMaxShots || h > 0x7fffffffu) return fail();
		ViewCarriedShot s;
		s.frame = frame;
		s.weapon = def();
		s.team = int16_t(int(r.U8()) - 1);
		s.x = place(0); s.y = place(0); s.z = place(0);
		s.vx = speed(); s.vy = speed(); s.vz = speed();
		s.g = speed();
		if (!r.Ok() || !shots_.emplace(h, s).second) return fail();
	}
	last = 0;
	for (uint32_t n = r.Count(kMaxShots, 7); n > 0 && r.Ok(); --n) {
		const uint32_t h = handle(last);
		const auto it = shots_.find(h);
		if (!r.Ok() || it == shots_.end()) return fail();
		ViewCarriedShot& s = it->second;
		s.frame = frame;
		s.x = place(0); s.y = place(0); s.z = place(0);
		s.vx = speed(); s.vy = speed(); s.vz = speed();
	}
	beams_.clear();
	for (uint32_t n = r.Count(kMaxShots, 8); n > 0 && r.Ok(); --n) {
		ViewProjectile p;
		p.beam = 1;
		p.weapon = def();
		p.team = int16_t(int(r.U8()) - 1);
		const int32_t x = place(0), y = place(0), z = place(0);
		const int32_t tx = place(x), ty = place(y), tz = place(z);
		p.x = float(x) / 8.0f; p.y = float(y) / 8.0f; p.z = float(z) / 8.0f;
		p.tx = float(tx) / 8.0f; p.ty = float(ty) / 8.0f; p.tz = float(tz) / 8.0f;
		beams_.push_back(p);
	}
	last = 0;
	for (uint32_t n = r.Count(kMaxUnits, 2); n > 0 && r.Ok(); --n) {
		const uint32_t h = handle(last);
		const auto it = units_.find(h);
		if (!r.Ok() || it == units_.end()) return fail();
		ViewCarried& c = it->second;
		const uint8_t mask = r.U8();
		if (mask == 0) return fail();
		if (mask & F_MOTION) {
			c.x = carriedOn(c.x, c.vx, c.frame); c.y = carriedOn(c.y, c.vy, c.frame); c.z = carriedOn(c.z, c.vz, c.frame);
			c.frame = frame;
		}
		if (mask & F_XZ) { c.x = place(c.x); c.z = place(c.z); }
		if (mask & F_Y) c.y = place(c.y);
		if (mask & F_VXZ) { c.vx = speed(); c.vz = speed(); }
		if (mask & F_VY) c.vy = speed();
		if (mask & F_HEADING) { c.heading = r.U8(); c.aim = r.U8(); }
		if (mask & F_HEALTH) c.health = r.U8();
		if (mask & F_BUILD) c.build = r.U8();
		if (mask & F_FLAGS) {
			const uint32_t flags = r.Varint();
			if (flags > 0xffff) return fail();
			c.flags = uint16_t(flags);
		}
	}
	if (!r.Done()) return fail();
	frame_ = frame;
	return true;
}

void ViewClient::Draw(int frame, ViewFrame& out) {
	out.Clear();
	out.frame = frame;
	const auto at = [frame](int32_t p, int32_t v, int since) {
		return float(double(p) + double(int64_t(v) * (frame - since)) / 16.0) / 8.0f;
	};
	for (const auto& [handle, c] : units_) {
		ViewUnit v;
		v.id = int32_t(handle);
		v.def = c.def; v.team = c.team; v.sight = c.sight;
		v.flags = c.flags;
		v.heading = int16_t(uint16_t(c.heading) << 8);
		v.aim = int16_t(uint16_t(c.aim) << 8);
		v.x = at(c.x, c.vx, c.frame); v.y = at(c.y, c.vy, c.frame); v.z = at(c.z, c.vz, c.frame);
		v.vx = float(c.vx) / 128.0f; v.vy = float(c.vy) / 128.0f; v.vz = float(c.vz) / 128.0f;
		v.health = uint16_t(c.health * 257u);
		v.build = uint16_t(c.build * 257u);
		out.units.push_back(v);
		out.look.push_back(1);
	}
	out.seen = int(out.units.size());
	out.gone.swap(gone_);
	gone_.clear();
	out.projectiles = beams_;
	for (const auto& [handle, s] : shots_) {
		ViewProjectile p;
		p.id = int32_t(handle);
		p.weapon = s.weapon; p.team = s.team;
		p.x = at(s.x, s.vx, s.frame);
		p.z = at(s.z, s.vz, s.frame);
		const double dt = frame - s.frame;
		p.y = float((double(s.y) + double(s.vy) * dt / 16.0 + double(s.g) * dt * (dt + 1) / 1024.0) / 8.0);
		p.vx = float(s.vx) / 128.0f; p.vy = float(s.vy) / 128.0f; p.vz = float(s.vz) / 128.0f;
		p.gravity = float(s.g) / 4096.0f;
		out.projectiles.push_back(p);
	}
}

}  // namespace commandsim
