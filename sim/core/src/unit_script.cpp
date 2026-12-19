// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Unit script animation and unit values (Recoil's CUnitScript), the script
// library and CUnitScriptEngine. The float arithmetic of the animation code is
// written in Recoil's order of operations; piece transforms are synced state.
#include "barsim/unit_script.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <tuple>

#include "barsim/cob.h"
#include "barsim/profile.h"
#include "barsim/worker_pool.h"

namespace barsim {

namespace {

constexpr float THREEPI = PI * 3.0f;

// Recoil's Sign(): zero counts as negative
float SignF(float v) { return float(int(v > 0.0f) * 2 - 1); }

// ClampRad: an angle in [0, 2*pi)
float ClampRad(float f) {
	f += 0.0f;   // turns -0 into +0
	f = f - TWOPI * std::floor(f / TWOPI);
	return f;
}

int SafeCastInt(float v) {
	if (!(v == v)) return 0;
	if (v >= 2147483648.0f) return 2147483647;
	if (v <= -2147483648.0f) return int(-2147483647 - 1);
	return ToInt(v);
}


}  // namespace

// A small generator of its own for hosts that do not supply one.
uint32_t UnitScriptHost::RandInt(uint32_t n) {
	rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5;
	return n == 0 ? 0 : rng_ % n;
}

// ---- CUnitScript -------------------------------------------------------------

CUnitScript::CUnitScript(UnitScriptEngine* engine, int unitId) : engine_(engine), unitId_(unitId) {}

CUnitScript::~CUnitScript() {
	// Remove us from possible animation ticking
	if (!HaveAnimations()) return;
	engine_->RemoveInstance(this);
}

void CUnitScript::AdoptUnitStateFrom(CUnitScript& old, bool identityPieces) {
	localModel = std::move(old.localModel);
	localModel.NewVersion();          // (this script numbers the pieces its own way)
	state_ = old.state_;
	maxReloadFrames = old.maxReloadFrames;
	if (identityPieces) {
		pieces.resize(localModel.pieces.size());
		for (size_t i = 0; i < pieces.size(); ++i) {
			pieces[i] = int(i);
			localModel.pieces[i].scriptPieceIndex = int16_t(i);
		}
	} else {
		pieces = old.pieces;
	}
}

int CUnitScript::ModelToScript(int lmodelPieceNum) const {
	if (!localModel.HasPiece(lmodelPieceNum)) return -1;
	return localModel.pieces[size_t(lmodelPieceNum)].scriptPieceIndex;
}

Vec3 CUnitScript::GetPiecePos(int scriptPieceNum) {
	if (!PieceExists(scriptPieceNum)) return Vec3();
	return localModel.GetAbsolutePos(pieces[size_t(scriptPieceNum)]);
}

Vec3 CUnitScript::GetPieceWorldPos(int scriptPieceNum, const ScriptUnitInfo& unit) {
	const Vec3 p = GetPiecePos(scriptPieceNum);
	// CSolidObject::GetObjectSpacePos
	return unit.pos + (unit.frontdir * p.z) + (unit.rightdir * p.x) + (unit.updir * p.y);
}

const float* CUnitScript::GetPieceMatrix(int scriptPieceNum) {
	if (!PieceExists(scriptPieceNum)) return nullptr;
	return localModel.GetModelSpaceMatrix(pieces[size_t(scriptPieceNum)]);
}

bool CUnitScript::GetEmitDirPos(int scriptPieceNum, Vec3& pos, Vec3& dir) {
	if (!PieceExists(scriptPieceNum)) return true;
	return localModel.GetEmitDirPos(pieces[size_t(scriptPieceNum)], pos, dir);
}

void CUnitScript::Emit(ScriptEvent::Type type, int a, int b, int c, int d, const std::string& name) {
	ScriptEvent e;
	e.type = type;
	e.unitId = unitId_;
	e.a = a; e.b = b; e.c = c; e.d = d;
	e.name = name;
	engine_->ReportEvent(e);
}

bool CUnitScript::UnitInfo(int unitId, ScriptUnitInfo& out) const {
	return engine_->Host().GetUnitInfo(unitId, out);
}

int CUnitScript::StoredValue(int val, bool& found) const {
	for (const auto& kv : state_.stored) {
		if (kv.first == val) { found = true; return kv.second; }
	}
	found = false;
	return 0;
}

void CUnitScript::StoreValue(int val, int param) {
	for (auto& kv : state_.stored) {
		if (kv.first == val) { kv.second = param; return; }
	}
	state_.stored.emplace_back(val, param);
}

void CUnitScript::ShowScriptError(const std::string& msg) {
	ScriptStats& stats = engine_->Stats();
	stats.scriptErrors++;
	stats.lastError = msg;
	Emit(ScriptEvent::ScriptError, 0, 0, 0, 0, msg);
}

void CUnitScript::ShowUnitScriptError(const std::string& error) {
	ShowScriptError("unitID=" + std::to_string(unitId_) + " error=\"" + error + "\"");
}

// CUnit::Activate / CUnit::Deactivate
void CUnitScript::SetActivated(bool on) {
	if (state_.activated == on) return;
	state_.activated = on;
	if (on) Activate(); else Deactivate();
}

/**
 * @brief Updates move animations
 * @return true if destination was reached, false otherwise
 */
bool CUnitScript::MoveToward(float& cur, float dest, float speed) {
	const float delta = dest - cur;

	if (Fabs(delta) <= speed) {
		cur = dest;
		return true;
	}

	cur += (speed * SignF(delta));
	return false;
}

/**
 * @brief Updates turn animations
 * @return true if destination was reached, false otherwise
 */
bool CUnitScript::TurnToward(float& cur, float dest, float speed) {
	// (fmod is exact, and so is the subtraction: x is at most twice TWOPI)
	const float x = dest - cur + THREEPI;
	float delta = ((x >= 0.0f && x < TWOPI) ? x : (x >= TWOPI && x < 2.0f * TWOPI) ? x - TWOPI : std::fmod(x, TWOPI)) - PI;

	if (Fabs(delta) <= speed) {
		cur = dest;
		return true;
	}

	cur = ClampRad(cur + speed * SignF(delta));
	return false;
}

// copy of MoveToward for now
bool CUnitScript::ScaleToward(float& cur, float dest, float speed) {
	const float delta = dest - cur;

	if (Fabs(delta) <= speed) {
		cur = dest;
		return true;
	}

	cur += (speed * SignF(delta));
	return false;
}

/**
 * @brief Updates spin animations
 * @param dest the final desired speed (NOT the final angle!)
 * @param divisor the deltatime
 * @return true if the desired speed is 0 and it is reached, false otherwise
 */
bool CUnitScript::DoSpin(float& cur, float dest, float& speed, float accel, int divisor) {
	const float delta = dest - speed;

	// Check if we are not at the final speed and
	// make sure we do not go past desired speed
	if (Fabs(delta) <= accel) {
		if ((speed = dest) == 0.0f)
			return true;
	} else {
		// accelerations are defined in speed/frame (at GAME_SPEED fps)
		speed += (accel * (float(GAME_SPEED) * 1.0f / float(divisor)) * SignF(delta));
	}

	cur = ClampRad(cur + (speed / float(divisor)));
	return false;
}

// The first half of the original CUnitScript::Tick: new piece positions from
// the animations, then the transforms of every piece that moved.
void CUnitScript::TickAllAnims(int deltaTime) {
	// (the key is unique per animation, so a list that is in order already,
	// which it is on most ticks, needs no sorting)
	const auto before = [](const AnimInfo& lhs, const AnimInfo& rhs) {
		return std::tie(lhs.piece, lhs.animType, lhs.axis) < std::tie(rhs.piece, rhs.animType, rhs.axis);
	};
	// (and one that is not is nearly so, and short)
	for (size_t i = 1; i < anims_.size(); ++i) {
		if (!before(anims_[i], anims_[i - 1])) continue;
		const AnimInfo moved = anims_[i];
		size_t k = i;
		for (; k > 0 && before(moved, anims_[k - 1]); --k) anims_[k] = anims_[k - 1];
		anims_[k] = moved;
	}

	const int tickRate = 1000 / deltaTime;

	doneAnims_.clear();

	for (AnimInfo& ai : anims_) {
		const int lmp = pieces[size_t(ai.piece)];
		bool finished = false;
		switch (ai.animType) {
			case ATurn: finished = TickTurnAnim(tickRate, lmp, ai); break;
			case ASpin: finished = TickSpinAnim(tickRate, lmp, ai); break;
			case AMove: finished = TickMoveAnim(tickRate, lmp, ai); break;
			case AScale: finished = TickScaleAnim(tickRate, lmp, ai); break;
			default: break;
		}
		if ((ai.done |= finished)) {
			if (ai.hasWaiting)
				doneAnims_.emplace_back(ai);
		}
#ifdef BARSIM_SYNC_WRITES
		const sync_writes::AnimRecord record{int32_t(ai.animType), ai.axis, ai.piece, ai.speed, ai.dest, ai.accel, uint8_t(ai.done), uint8_t(ai.hasWaiting), {0, 0}};
		syncChecksum_ = sync_writes::LiteHash(&record, sizeof record, syncChecksum_);
#endif
	}

	// spring::VectorEraseIfAll: the last element takes the place of a removed one
	for (size_t i = 0; i < anims_.size(); ) {
		if (anims_[i].done) {
			anims_[i] = anims_.back();
			anims_.pop_back();
		} else {
			++i;
		}
	}

	localModel.UpdateDirtyTransforms();
}

// The second half: tell listeners to unblock.
// @return true if there are still active animations
bool CUnitScript::TickAnimFinished() {
	for (size_t i = 0; i < doneAnims_.size(); ++i) {
		const AnimInfo ai = doneAnims_[i];
		AnimFinished(ai.animType, ai.piece, ai.axis);
	}
	return HaveAnimations();
}

bool CUnitScript::TickMoveAnim(int tickRate, int lmp, AnimInfo& ai) {
	Vec3 pos = localModel.pieces[size_t(lmp)].pos;
	float* axis = (ai.axis == 0) ? &pos.x : (ai.axis == 1) ? &pos.y : &pos.z;
	const bool ret = MoveToward(*axis, ai.dest, ai.speed / float(tickRate));
	localModel.SetPosition(lmp, pos);
	return ret;
}

bool CUnitScript::TickTurnAnim(int tickRate, int lmp, AnimInfo& ai) {
	Vec3 rot = localModel.pieces[size_t(lmp)].rot;
	float* axis = (ai.axis == 0) ? &rot.x : (ai.axis == 1) ? &rot.y : &rot.z;
	*axis = ClampRad(*axis);
	const bool ret = TurnToward(*axis, ai.dest, ai.speed / float(tickRate));
	localModel.SetRotation(lmp, rot);
	return ret;
}

bool CUnitScript::TickSpinAnim(int tickRate, int lmp, AnimInfo& ai) {
	Vec3 rot = localModel.pieces[size_t(lmp)].rot;
	float* axis = (ai.axis == 0) ? &rot.x : (ai.axis == 1) ? &rot.y : &rot.z;
	*axis = ClampRad(*axis);
	const bool ret = DoSpin(*axis, ai.dest, ai.speed, ai.accel, tickRate);
	localModel.SetRotation(lmp, rot);
	return ret;
}

bool CUnitScript::TickScaleAnim(int tickRate, int lmp, AnimInfo& ai) {
	float scale = localModel.pieces[size_t(lmp)].scale;
	const bool ret = ScaleToward(scale, ai.dest, ai.speed / float(tickRate));
	localModel.SetScaling(lmp, scale);
	return ret;
}

int CUnitScript::FindAnim(AnimType type, int piece, int axis) const {
	for (size_t i = 0; i < anims_.size(); ++i) {
		const AnimInfo& ai = anims_[i];
		if (ai.piece == piece && ai.axis == axis && ai.animType == type) return int(i);
	}
	return -1;
}

void CUnitScript::RemoveAnim(AnimType type, int animIndex) {
	if (animIndex < 0)
		return;

	// We need to unblock threads waiting on this animation, otherwise they will be lost in the void
	// NOTE: AnimFinished might result in new anims being added
	if (anims_[size_t(animIndex)].hasWaiting) {
		const int piece = anims_[size_t(animIndex)].piece;
		const int axis = anims_[size_t(animIndex)].axis;
		AnimFinished(type, piece, axis);
	}

	anims_[size_t(animIndex)] = anims_.back();
	anims_.pop_back();

	// If this was the last animation, remove from currently animating list
	if (HaveAnimations())
		return;

	engine_->RemoveInstance(this);
}

// Overwrites old information. This means that threads blocking on turn completion
// will now wait for this new turn instead.
void CUnitScript::AddAnim(AnimType type, int piece, int axis, float speed, float dest, float accel) {
	if (!PieceExists(piece)) {
		ShowUnitScriptError("[US::AddAnim] invalid script piece index");
		return;
	}
	if ((type != AScale && (axis < 0 || axis > 2))) {
		ShowUnitScriptError("[US::AddAnim] invalid axis");   // Recoil would index out of bounds
		return;
	}

	float destf = 0.0f;

	if (type == AMove) {
		const Vec3& offset = localModel.def->pieces[size_t(pieces[size_t(piece)])].offset;
		destf = ((axis == 0) ? offset.x : (axis == 1) ? offset.y : offset.z) + dest;
	} else {
		// clamp destination (angle) for turn-anims: mix(dest, ClampRad(dest), type == ATurn)
		destf = dest + (ClampRad(dest) - dest) * float(int(type == ATurn));
	}

	int animIndex = -1;
	AnimType overrideType = ANone;

	// first find an animation of a type we override: turns override spins
	// and the other way around. (SPEED-3: one walk over the list finds the
	// first of each, as two FindAnim would; the own one is looked for again
	// only when removing the other changed the list.)
	int ownIndex = -1;
	switch (type) {
		case ATurn:
		case ASpin: {
			overrideType = (type == ATurn) ? ASpin : ATurn;
			for (size_t i = 0; i < anims_.size(); ++i) {
				const AnimInfo& a = anims_[i];
				if (a.piece != piece || a.axis != axis) continue;
				if (a.animType == overrideType && animIndex < 0) animIndex = int(i);
				else if (a.animType == type && ownIndex < 0) ownIndex = int(i);
			}
		} break;
		case AMove: {
			overrideType = AMove;
			ownIndex = FindAnim(type, piece, axis);
		} break;
		case AScale: {
			overrideType = AScale;
			ownIndex = FindAnim(type, piece, axis);
		} break;
		default: {
			ownIndex = FindAnim(type, piece, axis);
		} break;
	}

	if (animIndex >= 0) {
		RemoveAnim(overrideType, animIndex);
		ownIndex = FindAnim(type, piece, axis);
	}

	// now an animation of our own type
	animIndex = ownIndex;

	AnimInfo* ai = nullptr;
	if (animIndex < 0) {
		// If we were not animating before, inform the engine of this so it can schedule us
		if (!HaveAnimations())
			engine_->AddInstance(this);

		ai = &anims_.emplace_back();
		ai->animType = type;
		ai->axis = axis;
		ai->piece = piece;
	} else {
		ai = &anims_[size_t(animIndex)];
	}

	ai->dest = destf;
	ai->speed = speed;
	ai->accel = accel;
	ai->done = false;
}

void CUnitScript::Spin(int piece, int axis, float speed, float accel) {
	const int animIndex = FindAnim(ASpin, piece, axis);

	// if we are already spinning, we may have to decelerate to the new speed
	if (animIndex >= 0) {
		AnimInfo* ai = &anims_[size_t(animIndex)];
		ai->dest = speed;

		if (accel > 0.0f) {
			ai->accel = accel;
		} else {
			// Go there instantly
			ai->speed = speed;
			ai->accel = 0.0f;
		}

		return;
	}

	// no acceleration means we start at desired speed instantly
	if (accel <= 0.0f) {
		AddAnim(ASpin, piece, axis, speed, speed, 0.0f);
	} else {
		AddAnim(ASpin, piece, axis, 0.0f, speed, accel);
	}
}

void CUnitScript::StopSpin(int piece, int axis, float decel) {
	const int animIndex = FindAnim(ASpin, piece, axis);

	if (decel <= 0.0f) {
		RemoveAnim(ASpin, animIndex);
	} else {
		if (animIndex < 0)
			return;

		AnimInfo* ai = &anims_[size_t(animIndex)];
		ai->dest = 0.0f;
		ai->accel = decel;
	}
}

void CUnitScript::Turn(int piece, int axis, float speed, float destination) {
	AddAnim(ATurn, piece, axis, Fabs(speed), ClampRad(destination), 0.0f);
}

void CUnitScript::Move(int piece, int axis, float speed, float destination) {
	AddAnim(AMove, piece, axis, Fabs(speed), destination, 0.0f);
}

void CUnitScript::Scale(int piece, float speed, float destination) {
	AddAnim(AScale, piece, -1, Fabs(speed), destination, 0.0f);
}

void CUnitScript::MoveNow(int piece, int axis, float destination) {
	if (!PieceExists(piece) || axis < 0 || axis > 2) {
		ShowUnitScriptError("[US::MoveNow] invalid script piece index");
		return;
	}
	const int lmp = pieces[size_t(piece)];

	Vec3 pos = localModel.pieces[size_t(lmp)].pos;
	const Vec3 ofs = localModel.def->pieces[size_t(lmp)].offset;
	float* cur = (axis == 0) ? &pos.x : (axis == 1) ? &pos.y : &pos.z;

	const float newValue = ((axis == 0) ? ofs.x : (axis == 1) ? ofs.y : ofs.z) + destination;
	if (*cur == newValue)
		return;

	engine_->Host().PieceChanges();
	*cur = newValue;
	localModel.SetPosition(lmp, pos);
}

void CUnitScript::TurnNow(int piece, int axis, float destination) {
	if (!PieceExists(piece) || axis < 0 || axis > 2) {
		ShowUnitScriptError("[US::TurnNow] invalid script piece index");
		return;
	}
	const int lmp = pieces[size_t(piece)];
	destination = ClampRad(destination);

	Vec3 rot = localModel.pieces[size_t(lmp)].rot;
	float* cur = (axis == 0) ? &rot.x : (axis == 1) ? &rot.y : &rot.z;

	if (*cur == destination)
		return;

	engine_->Host().PieceChanges();
	*cur = destination;
	localModel.SetRotation(lmp, rot);
}

void CUnitScript::ScaleNow(int piece, float destination) {
	if (!PieceExists(piece)) {
		ShowUnitScriptError("[US::ScaleNow] invalid script piece index");
		return;
	}
	const int lmp = pieces[size_t(piece)];
	if (localModel.pieces[size_t(lmp)].scale == destination)
		return;

	engine_->Host().PieceChanges();
	localModel.SetScaling(lmp, destination);
}

void CUnitScript::SetVisibility(int piece, bool visible) {
	if (!PieceExists(piece)) {
		ShowUnitScriptError("[US::SetVisibility] invalid script piece index");
		return;
	}
	engine_->Host().PieceChanges();
	localModel.SetVisible(pieces[size_t(piece)], visible);
}

// Effects are not simulated; the event carries where the piece is.
bool CUnitScript::EmitSfx(int sfxType, int sfxPiece) {
	if (!PieceExists(sfxPiece)) {
		ShowUnitScriptError("[US::EmitSFX] invalid script piece index");
		return false;
	}

	ScriptEvent e;
	e.type = ScriptEvent::EmitSfx;
	e.unitId = unitId_;
	e.a = sfxType;
	e.b = sfxPiece;
	e.dir = Vec3(0.0f, 1.0f, 0.0f);
	GetEmitDirPos(sfxPiece, e.pos, e.dir);
	engine_->ReportEvent(e);
	return true;
}

void CUnitScript::AttachUnit(int piece, int u) {
	// -1 is valid, indicates that the unit should be hidden
	if ((piece >= 0) && (!PieceExists(piece))) {
		ShowUnitScriptError("[US::AttachUnit] invalid script piece index");
		return;
	}
	Emit(ScriptEvent::AttachUnit, piece, u);
}

void CUnitScript::DropUnit(int u) {
	Emit(ScriptEvent::DropUnit, u);
}

// Returns true if there was an animation to listen to
bool CUnitScript::NeedsWait(AnimType type, int piece, int axis) {
	const int animIndex = FindAnim(type, piece, axis);

	if (animIndex < 0)
		return false;

	AnimInfo& ai = anims_[size_t(animIndex)];

	// if the animation is already finished, treat it as if it did not exist
	if (ai.done)
		return false;

	return (ai.hasWaiting = true);
}

// Piece projectiles are not simulated. Recoil draws three or four synced
// random numbers for a flying piece; that part of the stream is not consumed.
void CUnitScript::Explode(int piece, int flags) {
	if (!PieceExists(piece)) {
		ShowUnitScriptError("[US::Explode] invalid script piece index");
		return;
	}
	Emit(ScriptEvent::Explode, piece, flags);
}

void CUnitScript::ShowFlare(int piece) {
	if (!PieceExists(piece)) {
		ShowUnitScriptError("[US::ShowFlare] invalid script piece index");
		return;
	}
	Emit(ScriptEvent::ShowFlare, piece);
}

int CUnitScript::GetUnitVal(int val, int p1, int p2, int p3, int p4) {
	using namespace cobval;
	ScriptStats& stats = engine_->Stats();
	UnitScriptHost& host = engine_->Host();
	ScriptUnitInfo unit;
	const bool haveUnit = UnitInfo(unitId_, unit);
	// a value the host or this port cannot answer: placeholder, counted
	auto unimplemented = [&](int placeholder) { stats.unimplementedGets[val]++; return placeholder; };
	// a value another unit decides; `other` is only valid when this returns true
	ScriptUnitInfo other;
	auto otherUnit = [&](int id) { return UnitInfo(id, other); };
	// a value a SET may have stored; Recoil reads the unit's field, whose
	// starting value this port does not know
	auto stored = [&]() {
		bool found = false;
		const int v = StoredValue(val, found);
		return found ? v : unimplemented(0);
	};

	switch (val) {
	case ACTIVATION:
		return state_.activated;
	case STANDINGMOVEORDERS:
	case STANDINGFIREORDERS:
		return stored();

	case HEALTH: {
		if (p1 <= 0) {
			if (!haveUnit) return unimplemented(100);
			return ToInt((unit.health / unit.maxHealth) * 100.0f);
		}
		if (!otherUnit(p1))
			return 0;
		return ToInt((other.health / other.maxHealth) * 100.0f);
	}

	case INBUILDSTANCE:
		return state_.inBuildStance;
	case BUSY:
		return busy_;

	case PIECE_XZ: {
		if (!PieceExists(p1)) {
			ShowUnitScriptError("[US::GetUnitVal::PIECE_XZ] invalid script piece index");
			break;
		}
		if (!haveUnit) stats.unimplementedGets[val]++;
		const Vec3 absPos = GetPieceWorldPos(p1, unit);
		return PackXZ(absPos.x, absPos.z);
	}
	case PIECE_Y: {
		if (!PieceExists(p1)) {
			ShowUnitScriptError("[US::GetUnitVal::PIECE_Y] invalid script piece index");
			break;
		}
		if (!haveUnit) stats.unimplementedGets[val]++;
		const Vec3 absPos = GetPieceWorldPos(p1, unit);
		return ToInt(absPos.y * COBSCALE);
	}
	case PIECE_HEADING: {
		if (!PieceExists(p1)) {
			ShowUnitScriptError("[US::GetUnitVal::PIECE_HEADING] invalid script piece index");
			break;
		}
		const Vec3 dir = localModel.GetModelSpaceTransform(pieces[size_t(p1)]).MulDir(Vec3(0.0f, 0.0f, 1.0f));
		return HeadingFromVector(dir.x, dir.z, host.HeadingSignedOffset());
	}
	case PIECE_PITCH: {
		if (!PieceExists(p1)) {
			ShowUnitScriptError("[US::GetUnitVal::PIECE_PITCH] invalid script piece index");
			break;
		}
		const Vec3 dir = localModel.GetModelSpaceTransform(pieces[size_t(p1)]).MulDir(Vec3(0.0f, 0.0f, 1.0f));
		return int16_t(LibmAsin(Clamp(dir.y, -1.0f, 1.0f)) * RAD2TAANG);
	}
	case UNIT_XZ: {
		if (p1 <= 0) {
			if (!haveUnit) return unimplemented(0);
			return PackXZ(unit.pos.x, unit.pos.z);
		}
		if (!otherUnit(p1))
			return PackXZ(0, 0);
		return PackXZ(other.pos.x, other.pos.z);
	}
	case UNIT_Y: {
		if (p1 <= 0) {
			if (!haveUnit) return unimplemented(0);
			return ToInt(unit.pos.y * COBSCALE);
		}
		if (!otherUnit(p1))
			return 0;
		return ToInt(other.pos.y * COBSCALE);
	}
	case UNIT_HEIGHT: {
		if (p1 <= 0) {
			if (!haveUnit) return unimplemented(0);
			return ToInt(unit.radius * COBSCALE);
		}
		if (!otherUnit(p1))
			return 0;
		return ToInt(other.radius * COBSCALE);
	}

	case XZ_ATAN:
		if (!haveUnit) stats.unimplementedGets[val]++;
		return ToInt(RAD2TAANG * LibmAtan2(float(UnpackX(p1)), float(UnpackZ(p1))) + 32768 - unit.heading);
	case XZ_HYPOT:
		return ToInt(LibmHypot(float(UnpackX(p1)), float(UnpackZ(p1))) * COBSCALE);
	case ATAN:
		return ToInt(RAD2TAANG * LibmAtan2(float(p1), float(p2)));
	case HYPOT:
		return ToInt(LibmHypot(float(p1), float(p2)));
	case GROUND_HEIGHT:
		// CGround::GetHeightAboveWater
		return ToInt(std::max(host.GetGroundHeightReal(float(UnpackX(p1)), float(UnpackZ(p1))), 0.0f) * COBSCALE);
	case GROUND_WATER_HEIGHT:
		return ToInt(host.GetGroundHeightReal(float(UnpackX(p1)), float(UnpackZ(p1))) * COBSCALE);
	case BUILD_PERCENT_LEFT:
		if (!haveUnit) return unimplemented(0);
		return ToInt((1.0f - unit.buildProgress) * 100);

	case YARD_OPEN:
		return state_.yardOpen ? 1 : 0;
	case BUGGER_OFF:
		break;
	case ARMORED:
		return state_.armoredState ? 1 : 0;
	case VETERAN_LEVEL:
		return stored();
	case CURRENT_SPEED:
		if (!haveUnit) return unimplemented(0);
		return ToInt(unit.speedLen * COBSCALE);
	case ON_ROAD:
		return 0;
	case IN_WATER:
		if (!haveUnit) return unimplemented(0);
		return unit.inWater;
	case MAX_ID:
		return host.GetMaxUnits() - 1;
	case MY_ID:
		return unitId_;

	case UNIT_TEAM: {
		// (sic) Recoil answers with the script owner's team when the unit exists
		if (!haveUnit) return unimplemented(0);
		if (!otherUnit(p1)) return 0;
		return host.CobUnitTeamOfQueried() ? other.team : unit.team;
	}
	case UNIT_ALLIED: {
		if (!haveUnit) return unimplemented(0);
		if (otherUnit(p1))
			return host.AreAllied(unit.allyTeam, other.allyTeam) ? 1 : 0;
		return 0;
	}
	case UNIT_BUILD_PERCENT_LEFT: {
		if (otherUnit(p1))
			return ToInt((1.0f - other.buildProgress) * 100);
		return 0;
	}
	case MAX_SPEED:
		if (!haveUnit) return unimplemented(0);
		return ToInt(unit.maxSpeed * COBSCALE);
	case REVERSING:
		if (!haveUnit) return unimplemented(0);
		return int(unit.reversing);
	case CLOAKED:
		return unimplemented(0);        // no cloaking in the sim yet
	case WANT_CLOAK:
		return state_.wantCloak;
	case UPRIGHT:
		if (!haveUnit) return unimplemented(0);
		return unit.upright;
	case POW:
		return unimplemented(0);        // needs streflop's powf
	case PRINT:
		Emit(ScriptEvent::Print, p1, p2, p3, p4);
		break;
	case HEADING: {
		if (p1 <= 0) {
			if (!haveUnit) return unimplemented(0);
			return unit.heading;
		}
		if (otherUnit(p1))
			return other.heading;
		return -1;
	}
	case TARGET_ID:
		return unimplemented(-1);       // no weapons yet: "no target"
	case LAST_ATTACKER_ID:
		return unimplemented(-1);
	case LOS_RADIUS:
	case AIR_LOS_RADIUS:
	case RADAR_RADIUS:
	case JAMMER_RADIUS:
	case SONAR_RADIUS:
	case SONAR_JAM_RADIUS:
	case SEISMIC_RADIUS:
		return stored();

	case DO_SEISMIC_PING:
		Emit(ScriptEvent::SeismicPing, p1);
		break;

	case CURRENT_FUEL: // deprecated
		return 0;
	case TRANSPORT_ID:
		if (!haveUnit) return unimplemented(-1);
		return unit.transporterId;
	case SHIELD_POWER:
		return unimplemented(-1);

	case STEALTH:
		return state_.stealth;
	case SONAR_STEALTH:
		return state_.sonarStealth;

	case CRASHING:
		return int(haveUnit && unit.crashing);

	case COB_ID: {
		if (p1 <= 0) {
			if (!haveUnit) return unimplemented(-1);
			return unit.cobID;
		}
		return otherUnit(p1) ? other.cobID : -1;
	}

	case PLAY_SOUND:
		// sound ids only exist for TA:K scripts; BAR's have none, and Recoil
		// answers 1 for an index outside the (empty) table
		Emit(ScriptEvent::PlaySound, p1, p2, p3, p4);
		return 1;

	case SET_WEAPON_UNIT_TARGET:
	case SET_WEAPON_GROUND_TARGET:
		return unimplemented(0);

	case COB_MIN:
		return std::min(p1, p2);
	case COB_MAX:
		return std::max(p1, p2);
	case ABS:
		return std::abs(p1);
	case KSIN:
		return ToInt(1024 * Sin(TAANG2RAD * float(p1)));
	case KCOS:
		return ToInt(1024 * Cos(TAANG2RAD * float(p1)));
	case KTAN: {
		const float res = 1024 * LibmTan(TAANG2RAD * float(p1));
		return (res == res) ? SafeCastInt(res) : 0;
	}
	case SQRT: {
		if (p1 < 0) return 0;           // NaN in Recoil, sanitized to 0
		return SafeCastInt(Sqrt(float(p1)));
	}

	case FLANK_B_MODE:
	case FLANK_B_MOBILITY_ADD:
	case FLANK_B_MAX_DAMAGE:
	case FLANK_B_MIN_DAMAGE:
		return stored();
	case FLANK_B_DIR:
		return unimplemented(p1 >= 1 && p1 <= 7 ? 0 : -1);

	case KILL_UNIT:
		// (the host kills the unit: Sim::ScriptKillUnit)
		Emit(ScriptEvent::KillUnit, p1, p2, p3);
		return 1;

	case WEAPON_RELOADSTATE:
	case WEAPON_RELOADTIME:
	case WEAPON_ACCURACY:
	case WEAPON_SPRAY:
	case WEAPON_RANGE:
	case WEAPON_PROJECTILE_SPEED: {
		int result = -1;
		if (host.WeaponValue(unitId_, val, p1, p2, result)) return result;
		return unimplemented(-1);       // what Recoil answers for a weapon that does not exist
	}

	case GAME_FRAME:
		return host.GetGameFrame();

	default:
		ShowUnitScriptError("[US::GetUnitVal] unknown get-constant " + std::to_string(val) + " (params = " + std::to_string(p1) + " "
			+ std::to_string(p2) + " " + std::to_string(p3) + " " + std::to_string(p4) + ")");
	}

	return 0;
}

void CUnitScript::SetUnitVal(int val, int param) {
	using namespace cobval;
	ScriptStats& stats = engine_->Stats();
	UnitScriptHost& host = engine_->Host();
	// a value the simulation owns: hand it over, or remember it and count it
	auto toHost = [&]() {
		if (!host.SetUnitValue(unitId_, val, param)) {
			StoreValue(val, param);
			stats.unimplementedSets[val]++;
		}
	};

	switch (val) {
		case ACTIVATION: {
			// Recoil gives an ON/OFF order to units that can be switched and
			// calls CUnit::Activate / Deactivate otherwise; both end in the
			// same state change and callin.
			// (a host that keeps the unit does it, and comes back here through
			// CUnit::Activate / Deactivate)
			if (!host.SetUnitValue(unitId_, val, param)) SetActivated(param != 0);
		} break;

		case STANDINGMOVEORDERS: {
			if (param >= 0 && param <= 2) toHost();
		} break;
		case STANDINGFIREORDERS: {
			if (param >= 0 && param <= 3) toHost();
		} break;

		case INBUILDSTANCE: {
			state_.inBuildStance = (param != 0);
		} break;
		case BUSY: {
			busy_ = (param != 0);
		} break;

		case HEALTH:
		case PIECE_XZ:
		case PIECE_Y:
		case UNIT_XZ:
		case UNIT_Y:
		case UNIT_HEIGHT:
		case XZ_ATAN:
		case XZ_HYPOT:
		case ATAN:
		case HYPOT:
		case GROUND_HEIGHT:
		case GROUND_WATER_HEIGHT:
		case BUILD_PERCENT_LEFT:
		case CURRENT_FUEL:
			break;

		case YARD_OPEN: {
			// Recoil opens or closes the yard on the blocking map when nothing
			// is in the way; the host does that part when it handles the SET.
			if (!host.SetUnitValue(unitId_, val, param))
				state_.yardOpen = (param != 0);
			Emit(ScriptEvent::YardOpen, param != 0);
		} break;

		case BUGGER_OFF: {
			if (param != 0) {
				state_.buggerOffRequests++;
				host.SetUnitValue(unitId_, val, param);
				Emit(ScriptEvent::BuggerOff);
			}
		} break;

		case ARMORED: {
			state_.armoredState = (param != 0);
			host.SetUnitValue(unitId_, val, param);
		} break;

		case CLOAKED:
		case WANT_CLOAK: {
			state_.wantCloak = !!param;
			host.SetUnitValue(unitId_, WANT_CLOAK, param);
		} break;
		case STEALTH: {
			state_.stealth = !!param;
			host.SetUnitValue(unitId_, val, param);
		} break;
		case SONAR_STEALTH: {
			state_.sonarStealth = !!param;
		} break;
		case CEG_DAMAGE: {
			state_.cegDamage = param;
		} break;

		case VETERAN_LEVEL:
		case MAX_SPEED:
		case UPRIGHT:
		case HEADING:
		case LOS_RADIUS:
		case AIR_LOS_RADIUS:
		case RADAR_RADIUS:
		case JAMMER_RADIUS:
		case SONAR_RADIUS:
		case SONAR_JAM_RADIUS:
		case SEISMIC_RADIUS:
		case SHIELD_POWER:
		case CRASHING:
		case CHANGE_TARGET:
		case FLANK_B_MODE:
		case FLANK_B_MOBILITY_ADD:
		case FLANK_B_MAX_DAMAGE:
		case FLANK_B_MIN_DAMAGE: {
			toHost();
		} break;

		default: {
			ShowUnitScriptError("[US::SetUnitVal] unknown set-constant " + std::to_string(val));
		}
	}
}

void CUnitScript::HashState(StateSink& sink) const {
	sink.Put(unitId_,
	         int(IsCob()));
	const uint32_t flags = uint32_t(busy_) | (uint32_t(state_.activated) << 1) | (uint32_t(state_.inBuildStance) << 2)
		| (uint32_t(state_.yardOpen) << 3) | (uint32_t(state_.armoredState) << 4) | (uint32_t(state_.wantCloak) << 5)
		| (uint32_t(state_.stealth) << 6) | (uint32_t(state_.sonarStealth) << 7);
	sink.Put(int32_t(flags),
	         state_.buggerOffRequests,
	         state_.cegDamage,
	         int32_t(state_.stored.size()));
	for (const auto& kv : state_.stored) { sink.Put(kv.first); sink.Put(kv.second); }

	sink.Put(int32_t(localModel.pieces.size()));
	if (sink.Old()) {
		for (const LocalModelPiece& p : localModel.pieces) sink.Put(p.pos, p.rot, p.scale, int(p.scriptSetVisible));
	} else {
		sink.U64(localModel.PoseDigest(sink));     // (the same of the same pieces; kept while none changes)
	}
	sink.Put(int32_t(anims_.size()));
	for (const AnimInfo& ai : anims_) {
		sink.Put(int(ai.animType), ai.axis, ai.piece, ai.speed, ai.dest, ai.accel, int(ai.done) | (int(ai.hasWaiting) << 1));
	}
}

void NullUnitScript::Killed(float, float) {
	Emit(ScriptEvent::KilledFinished, -1);
}

// ---- ScriptLibrary -----------------------------------------------------------

ScriptLibrary::ScriptLibrary() = default;
ScriptLibrary::~ScriptLibrary() = default;

std::string ScriptLibrary::Lower(std::string_view s) {
	std::string out(s);
	for (char& c : out) {
		if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
		if (c == '\\') c = '/';
	}
	return out;
}

std::string ScriptLibrary::ScriptKey(std::string_view scriptName) {
	return Lower(scriptName);
}

std::string ScriptLibrary::ModelKey(std::string_view modelName) {
	std::string key = Lower(modelName);
	if (key.empty()) return key;
	if (key.rfind("objects3d/", 0) != 0) key = "objects3d/" + key;
	return key;
}

bool ScriptLibrary::AddCobFile(std::string_view name, std::string_view bytes, std::string& error) {
	auto file = std::make_unique<CobFile>();
	const std::string key = ScriptKey(name);
	if (!file->Load(key, bytes, error)) return false;
	cobFiles_[key] = std::move(file);
	return true;
}

bool ScriptLibrary::AddModel(ModelDef model, std::string& error) {
	model.name = Lower(model.name);
	if (!model.Finish(error)) return false;
	const std::string key = model.name;
	models_[key] = std::move(model);
	return true;
}

bool ScriptLibrary::LoadModelsJson(const Json& root, std::string& error) {
	if (root.Str("schema", "") != "barsim.model_pieces.v1") { error = "models: expected schema barsim.model_pieces.v1"; return false; }
	const Json& models = root["models"];
	if (!models.IsObject()) { error = "models: no models table"; return false; }
	for (const auto& kv : models.object) {
		ModelDef def;
		if (!def.LoadJson(Lower(kv.first), kv.second, error)) return false;
		const std::string key = def.name;
		models_[key] = std::move(def);
	}
	return true;
}

bool ScriptLibrary::LoadModelsJsonText(std::string_view text, std::string& error) {
	Json root;
	if (!Json::Parse(text, root, error)) return false;
	return LoadModelsJson(root, error);
}

bool ScriptLibrary::LoadScriptsIndexJsonText(std::string_view text, std::string& error) {
	Json root;
	if (!Json::Parse(text, root, error)) return false;
	if (root.Str("schema", "") != "barsim.scripts_index.v1") { error = "scripts index: expected schema barsim.scripts_index.v1"; return false; }
	const Json& units = root["units"];
	if (!units.IsObject()) { error = "scripts index: no units table"; return false; }
	for (const auto& kv : units.object) {
		if (!kv.second.Bool("luaShadowsCob", false)) continue;
		AddLuaShadow(kv.second.Str("script", ""), kv.second.Str("luaScript", ""));
	}
	return true;
}

void ScriptLibrary::AddLuaShadow(std::string_view scriptName, std::string_view luaFile) {
	const std::string key = ScriptKey(scriptName);
	if (!key.empty()) luaShadows_[key] = Lower(luaFile);
}

const std::string* ScriptLibrary::LuaShadow(std::string_view scriptName) const {
	const auto it = luaShadows_.find(ScriptKey(scriptName));
	return it == luaShadows_.end() ? nullptr : &it->second;
}

CobFile* ScriptLibrary::FindCobFile(std::string_view name) {
	const auto it = cobFiles_.find(ScriptKey(name));
	return it == cobFiles_.end() ? nullptr : it->second.get();
}

const ModelDef* ScriptLibrary::FindModel(std::string_view name) const {
	const auto it = models_.find(ModelKey(name));
	return it == models_.end() ? nullptr : &it->second;
}

// ---- UnitScriptEngine ----------------------------------------------------------

UnitScriptEngine::UnitScriptEngine() : cobEngine_(std::make_unique<CobEngine>(this)) {
	cobEngine_->Init();
}

UnitScriptEngine::~UnitScriptEngine() {
	// scripts unregister their threads from the COB engine as they go
	scripts_.clear();
}

void UnitScriptEngine::Init(UnitScriptHost* host) {
	scripts_.clear();
	scriptCount_ = 0;
	animating_.clear();
	currentScript_ = nullptr;
	cobEngine_->Init();
	host_ = (host != nullptr) ? host : &defaultHost_;
	stats_ = ScriptStats();
}

CUnitScript* UnitScriptEngine::CreateScript(int unitId, std::string_view scriptName, std::string_view modelName) {
	if (unitId < 0) return nullptr;
	DestroyScript(unitId);
	if (size_t(unitId) >= scripts_.size()) scripts_.resize(size_t(unitId) + 1);

	const ModelDef* model = (library_ != nullptr) ? library_->FindModel(modelName) : nullptr;
	CobFile* file = nullptr;
	// Lua scripts are not loaded here; only .cob files give a COB instance
	const std::string key = ScriptLibrary::ScriptKey(scriptName);
	if (library_ != nullptr && model != nullptr && key.size() > 4 && key.compare(key.size() - 4, 4, ".cob") == 0)
		file = library_->FindCobFile(key);

	std::unique_ptr<CUnitScript> script;
	if (file != nullptr) {
		script = std::make_unique<CobInstance>(this, file, unitId, model);
	} else {
		script = std::make_unique<NullUnitScript>(this, unitId);
		if (model != nullptr) {
			script->localModel.SetModel(model);
			// the mapping is 1:1 without a COB script
			script->pieces.resize(model->pieces.size());
			for (size_t i = 0; i < script->pieces.size(); ++i) script->pieces[i] = int(i);
		}
	}
	scripts_[size_t(unitId)] = std::move(script);
	scriptCount_++;
	return scripts_[size_t(unitId)].get();
}

CUnitScript* UnitScriptEngine::ReplaceScript(int unitId, std::unique_ptr<CUnitScript> script) {
	if (unitId < 0 || size_t(unitId) >= scripts_.size() || scripts_[size_t(unitId)] == nullptr || script == nullptr) return nullptr;
	script->AdoptUnitStateFrom(*scripts_[size_t(unitId)], script->IsLua());
	// (the old script's destructor takes it off the animating list and ends
	// its COB threads)
	scripts_[size_t(unitId)] = std::move(script);
	return scripts_[size_t(unitId)].get();
}

void UnitScriptEngine::DestroyScript(int unitId) {
	if (unitId < 0 || size_t(unitId) >= scripts_.size() || scripts_[size_t(unitId)] == nullptr) return;
	scripts_[size_t(unitId)].reset();
	scriptCount_--;
}

CUnitScript* UnitScriptEngine::GetScript(int unitId) {
	if (unitId < 0 || size_t(unitId) >= scripts_.size()) return nullptr;
	return scripts_[size_t(unitId)].get();
}

const CUnitScript* UnitScriptEngine::GetScript(int unitId) const {
	if (unitId < 0 || size_t(unitId) >= scripts_.size()) return nullptr;
	return scripts_[size_t(unitId)].get();
}

size_t UnitScriptEngine::CobScriptCount() const {
	size_t n = 0;
	for (const auto& s : scripts_) n += (s != nullptr && s->IsCob()) ? 1 : 0;
	return n;
}

void UnitScriptEngine::AddInstance(CUnitScript* instance) {
	if (instance == currentScript_)
		return;
	animating_.push_back(instance);
}

void UnitScriptEngine::RemoveInstance(CUnitScript* instance) {
	if (instance == currentScript_)
		return;
	// spring::VectorErase: the last element takes its place
	const auto it = std::find(animating_.begin(), animating_.end(), instance);
	if (it == animating_.end()) return;
	*it = animating_.back();
	animating_.pop_back();
}

#ifdef BARSIM_SYNC_WRITES
// "BARSIM_SYNC_ANIMS=file": every animation before its tick, as text, for finding
// the one that differs
static void DumpAnims(const std::vector<CUnitScript*>& animating) {
	static std::FILE* out = (std::getenv("BARSIM_SYNC_ANIMS") != nullptr) ? std::fopen(std::getenv("BARSIM_SYNC_ANIMS"), "w") : nullptr;
	static int tick = -1;
	++tick;
	if (out == nullptr) return;
	for (size_t i = 0; i < animating.size(); ++i) {
		std::vector<CUnitScript::AnimInfo> sorted = animating[i]->GetLiveAnims();
		std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return std::tie(a.piece, a.animType, a.axis) < std::tie(b.piece, b.animType, b.axis); });
		for (const auto& a : sorted)
			std::fprintf(out, "%d %d %08x | %d %d %d %.9g %.9g %.9g %d %d unit %d\n", tick, int(i), animating[i]->SyncChecksum(), a.piece, int(a.animType), a.axis,
			             double(a.speed), double(a.dest), double(a.accel), int(a.done), int(a.hasWaiting), animating[i]->GetUnitId());
	}
}
#endif

void UnitScriptEngine::Tick(int deltaTime) {
	BARSIM_PHASES("script threads");
	cobEngine_->Tick(deltaTime);

	BARSIM_PHASE("animations");
	SYNC_ONLY(DumpAnims(animating_);)
	// tick all script instances that have registered themselves as animating
	if (workers_ == nullptr || workers_->Threads() == 1) {
		for (size_t i = 0; i < animating_.size(); ++i) animating_[i]->TickAllAnims(deltaTime);
	} else {
		workers_->Run(animating_.size(), 8, 32, [this, deltaTime](int, size_t begin, size_t end) {
			for (size_t i = begin; i < end; ++i) animating_[i]->TickAllAnims(deltaTime);
		});
	}

	BARSIM_PHASE("finished animations");
	SYNC_ONLY(uint32_t syncSum = 0;)
	for (size_t i = 0; i < animating_.size(); /*NO-OP*/) {
		currentScript_ = animating_[i];
		// spring::hash_combine(uint32_t, uint32_t)
		SYNC_ONLY(syncSum = sync_writes::ChainValue(syncSum, currentScript_->SyncChecksum());)

		if (!currentScript_->TickAnimFinished()) {
			animating_[i] = animating_.back();
			animating_.pop_back();
			continue;
		}
		i++;
	}

	currentScript_ = nullptr;
	SYNC_VALUE(syncSum, 0);
	// cobEngine->RunDeferredCallins(): unsynced Lua only; reported as events when queued
}

void UnitScriptEngine::ReportEvent(const ScriptEvent& event) {
	stats_.events[size_t(event.type)]++;
	host_->OnScriptEvent(event);
}

void UnitScriptEngine::HashState(StateSink& sink) const {
	sink.Put(int32_t(scriptCount_));
	for (const auto& s : scripts_) {
		if (s != nullptr) s->HashState(sink);
	}
	sink.Put(int32_t(animating_.size()));
	for (const CUnitScript* s : animating_) sink.Put(s->GetUnitId());
	cobEngine_->HashState(sink);
}

}  // namespace barsim
