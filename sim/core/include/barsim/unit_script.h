// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Unit scripts: the animation half of Recoil's script system (CUnitScript:
// Turn / Move / Spin / StopSpin / Scale, the per-frame animation tick and the
// wait-for-turn / wait-for-move listeners, GET / SET unit values, piece
// visibility), CNullUnitScript, and CUnitScriptEngine, which owns every
// script of one simulation and ticks them once per frame. The COB virtual
// machine that drives these lives in cob.h.
//
// This code does not know the Sim. It talks to the rest of the simulation
// through UnitScriptHost; whatever the host cannot answer yet returns 0 and is
// counted in ScriptStats so tests can see it.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "barsim/fmath.h"
#include "barsim/model_pieces.h"
#include "barsim/sync_writes.h"

namespace barsim {

class WorkerPool;

class CobEngine;
class CobFile;
class UnitScriptEngine;

constexpr int MAX_WEAPONS_PER_UNIT = 32;
constexpr int MAX_COB_ARGS = 16;
constexpr int MAX_LUA_COB_ARGS = 10;
using CobArgs = std::array<int, 1 + MAX_COB_ARGS>;   // [0] = count going in, results coming out

constexpr int COBSCALE = 65536;
constexpr int COBSCALE_HALF = COBSCALE / 2;
constexpr float COBSCALE_INV = 1.0f / COBSCALE;
constexpr float RAD2TAANG = COBSCALE_HALF / PI;
constexpr float TAANG2RAD = PI / COBSCALE_HALF;

inline int PackXZ(float x, float z) { return int(uint32_t(ToInt(x)) << 16) + (ToInt(z) & 0xffff); }
inline int UnpackX(int xz) { return int16_t(uint32_t(xz) >> 16); }
inline int UnpackZ(int xz) { return int16_t(uint32_t(xz) & 0xffff); }

// What GET can ask the simulation about a unit.
struct ScriptUnitInfo {
	Vec3 pos;
	Vec3 frontdir{0.0f, 0.0f, 1.0f}, rightdir{-1.0f, 0.0f, 0.0f}, updir{0.0f, 1.0f, 0.0f};
	int16_t heading = 0;
	float health = 1.0f, maxHealth = 1.0f;
	float buildProgress = 1.0f;
	float radius = 0.0f;
	float speedLen = 0.0f;          // CUnit::speed.w, elmos per frame
	float maxSpeed = 0.0f;          // moveType->GetMaxSpeed(), elmos per frame
	int team = 0, allyTeam = 0;
	int cobID = -1;
	bool reversing = false;
	bool upright = false;
	bool inWater = false;
	bool crashing = false;              // CSolidObject::IsCrashing
	int transporterId = -1;             // CUnit::transporter
};

// Things a script does to the world that the sim does not act on yet (or only
// partly). Not synced state; a host may record them, draw them or ignore them.
struct ScriptEvent {
	enum Type {
		EmitSfx,        // a = sfx type, b = script piece; pos / dir in unit space
		Explode,        // a = script piece, b = flags
		ShowFlare,      // a = script piece
		PlaySound,      // a = sound index, b = volume
		LuaCall,        // name; a = argument count (the call into BAR's Lua gadgets)
		DeferredLuaCall,
		AttachUnit,     // a = script piece, b = unit id
		DropUnit,       // a = unit id
		KillUnit,       // a = unit id (0 = self), b = self destruct, c = reclaimed
		YardOpen,       // a = 1 open, 0 close
		BuggerOff,
		SeismicPing,    // a = size
		Print,          // a..d
		KilledFinished, // a = wreck level returned by Killed (-1 = none)
		AimFinished,    // a = weapon number, b = 1 if the aim script returned 1
		AimShieldFinished,  // a = weapon number, b = enabled
		ScriptError,    // name = message
		NumTypes
	};
	Type type = EmitSfx;
	int unitId = -1;
	int a = 0, b = 0, c = 0, d = 0;
	Vec3 pos, dir;
	std::string name;
};

class UnitScriptHost {
public:
	virtual ~UnitScriptHost() = default;

	virtual bool GetUnitInfo(int /*unitId*/, ScriptUnitInfo& /*out*/) const { return false; }
	virtual float GetGroundHeightReal(float /*x*/, float /*z*/) const { return 0.0f; }   // CGround::GetHeightReal
	virtual int GetGameFrame() const { return 0; }
	// A script is about to move, turn or hide one of its unit's pieces at once (not animate it).
	virtual void PieceChanges() {}
	virtual int GetMaxUnits() const { return 32768; }
	// dac5bc5a8 (2026.11.06): get UNIT_TEAM answers with the queried unit's team
	virtual bool CobUnitTeamOfQueried() const { return false; }
	// d1353cc54 (2026.11.06): the heading division's offset (fmath.h HeadingFromVector)
	virtual bool HeadingSignedOffset() const { return false; }
	virtual bool AreAllied(int allyTeamA, int allyTeamB) const { return allyTeamA == allyTeamB; }
	// gsRNG.NextInt(n): a synced random number in [0, n). The native sim cannot
	// share Recoil's stream; scripts that draw random numbers will not match it.
	virtual uint32_t RandInt(uint32_t n);
	// SET of a value the simulation owns (MAX_SPEED, HEADING, UPRIGHT, ...).
	// Return false when it is not handled; the script engine then just
	// remembers the value and counts the SET as unimplemented.
	virtual bool SetUnitValue(int /*unitId*/, int /*val*/, int /*param*/) { return false; }
	// call-script lua_X(...): BAR's synced Lua. args[0] is the status going
	// out (1 = success), results go in args[1..]. Default: no such function.
	virtual bool LuaCall(const std::string& /*name*/, int /*unitId*/, int /*argCount*/, int* /*args*/) { return false; }
	// GET WEAPON_RELOADSTATE / RELOADTIME / ACCURACY / SPRAY / RANGE /
	// PROJECTILE_SPEED (p1 > 0: weapon p1's value; p1 < 0: weapon -p1's value is
	// set to p2 and the old one answered). Return false when not handled: the
	// script engine then answers -1, as Recoil does for a weapon that does not exist.
	virtual bool WeaponValue(int /*unitId*/, int /*val*/, int /*p1*/, int /*p2*/, int& /*result*/) { return false; }
	virtual void OnScriptEvent(const ScriptEvent& /*event*/) {}

private:
	uint32_t rng_ = 0x9E3779B9u;
};

// Counters for tests and reports. Not synced state.
struct ScriptStats {
	std::map<int, uint64_t> unimplementedGets;   // GET value id -> times it was answered with a placeholder
	std::map<int, uint64_t> unimplementedSets;   // SET value id -> times it was only remembered
	std::array<uint64_t, ScriptEvent::NumTypes> events{};
	uint64_t randCalls = 0;
	uint64_t scriptErrors = 0;
	uint64_t threadsStarted = 0;
	uint64_t opcodesRun = 0;
	std::string lastError;
};

// Unit state that in Recoil lives on CUnit but that scripts set and the engine
// reads back. The sim reads these through CUnitScript.
struct ScriptUnitState {
	bool activated = false;         // ACTIVATION (CUnit::activated)
	bool inBuildStance = false;     // INBUILDSTANCE
	bool yardOpen = false;          // YARD_OPEN
	bool armoredState = false;      // ARMORED
	bool wantCloak = false;
	bool stealth = false;
	bool sonarStealth = false;
	int buggerOffRequests = 0;      // times the script SET BUGGER_OFF to non-zero
	int cegDamage = 0;
	std::vector<std::pair<int, int>> stored;   // other SET values, by id, in first-set order
};

class CUnitScript {
public:
	enum AnimType { ANone = -1, ATurn = 0, ASpin = 1, AMove = 2, AScale = 3, ACount = 4 };

	struct AnimInfo {
		AnimType animType = ANone;
		int axis = -1;
		int piece = -1;
		float speed = 0.0f;
		float dest = 0.0f;      // final position when turning or moving, final speed when spinning
		float accel = 0.0f;     // spinning only, can be negative
		bool done = false;
		bool hasWaiting = false;
	};

	CUnitScript(UnitScriptEngine* engine, int unitId);
	virtual ~CUnitScript();
	CUnitScript(const CUnitScript&) = delete;
	CUnitScript& operator=(const CUnitScript&) = delete;

	int GetUnitId() const { return unitId_; }
	SYNC_ONLY(uint32_t SyncChecksum() const { return syncChecksum_; })
	bool IsBusy() const { return busy_; }
	virtual bool IsCob() const { return false; }
	// A Lua unit script (CLuaUnitScript, sim/lua): the core only needs to know
	// that the unit's script is BAR's own, so its stand-ins step aside.
	virtual bool IsLua() const { return false; }
	// Spring.UnitScript.CreateScript replaces a unit's script. In Recoil the
	// model instance and the script-set unit state live on the unit and stay;
	// here they live on the script, so the new one takes them over. With
	// `identityPieces` script piece n is model piece n (Lua scripts).
	void AdoptUnitStateFrom(CUnitScript& old, bool identityPieces);

	// --- pieces -------------------------------------------------------------
	LocalModel localModel;              // the unit's model instance (empty when the model is unknown)
	std::vector<int> pieces;            // script piece number -> model piece index, -1 = not in the model

	bool PieceExists(int scriptPieceNum) const {
		return scriptPieceNum >= 0 && size_t(scriptPieceNum) < pieces.size() && pieces[size_t(scriptPieceNum)] >= 0;
	}
	int ScriptToModel(int scriptPieceNum) const { return PieceExists(scriptPieceNum) ? pieces[size_t(scriptPieceNum)] : -1; }
	int ModelToScript(int lmodelPieceNum) const;
	// CUnitScript::GetPiecePos: the piece's position in the unit's space.
	// Returns the zero vector for a piece that does not exist, as Recoil does.
	Vec3 GetPiecePos(int scriptPieceNum);
	// whether a piece that exists has moved since it was last asked for
	bool PieceDirty(int scriptPieceNum) const { return !PieceExists(scriptPieceNum) || localModel.Dirty(pieces[size_t(scriptPieceNum)]); }
	// The same in the world, given where the unit is (CSolidObject::GetObjectSpacePos).
	Vec3 GetPieceWorldPos(int scriptPieceNum, const ScriptUnitInfo& unit);
	// Model-space matrix of a piece (what Spring.GetUnitPieceMatrix returns);
	// null when the piece does not exist.
	const float* GetPieceMatrix(int scriptPieceNum);
	bool GetEmitDirPos(int scriptPieceNum, Vec3& pos, Vec3& dir);

	// --- animation (CUnitScript) ---------------------------------------------
	void TickAllAnims(int deltaTime);
	bool TickAnimFinished();
	void Spin(int piece, int axis, float speed, float accel);
	void StopSpin(int piece, int axis, float decel);
	void Turn(int piece, int axis, float speed, float destination);
	void Move(int piece, int axis, float speed, float destination);
	void MoveNow(int piece, int axis, float destination);
	void TurnNow(int piece, int axis, float destination);
	void Scale(int piece, float speed, float destination);
	void ScaleNow(int piece, float destination);
	bool NeedsWait(AnimType type, int piece, int axis);
	bool IsInAnimation(AnimType type, int piece, int axis) { return FindAnim(type, piece, axis) >= 0; }
	bool HaveAnimations() const { return !anims_.empty(); }
	const std::vector<AnimInfo>& GetLiveAnims() const { return anims_; }

	void SetVisibility(int piece, bool visible);
	bool EmitSfx(int sfxType, int sfxPiece);
	void AttachUnit(int piece, int unit);
	void DropUnit(int unit);
	void Explode(int piece, int flags);
	void ShowFlare(int piece);
	int GetUnitVal(int val, int p1, int p2, int p3, int p4);
	void SetUnitVal(int val, int param);

	// --- unit state scripts own ------------------------------------------------
	const ScriptUnitState& State() const { return state_; }
	bool InBuildStance() const { return state_.inBuildStance; }
	bool YardOpen() const { return state_.yardOpen; }
	bool Activated() const { return state_.activated; }
	// CUnit::Activate / Deactivate: flips the state and runs the callin, once.
	void SetActivated(bool on);
	void SetArmoredState(bool on) { state_.armoredState = on; }
	// What the engine itself does to these (a factory opening its yard, a
	// builder losing its target): set without running anything.
	void SetInBuildStance(bool on) { state_.inBuildStance = on; }
	void SetYardOpen(bool open) { state_.yardOpen = open; }
	int maxReloadFrames = 0;            // longest weapon reload, for SetMaxReloadTime in Create

	bool HasSetSFXOccupy() const { return hasSetSFXOccupy_; }
	bool HasRockUnit() const { return hasRockUnit_; }
	bool HasStartBuilding() const { return hasStartBuilding_; }
	virtual bool HasBlockShot(int /*weaponNum*/) const { return false; }
	virtual bool HasTargetWeight(int /*weaponNum*/) const { return false; }

	// --- callins, called throughout the sim -------------------------------------
	virtual void RawCall(int functionId) = 0;
	virtual void Create() = 0;
	virtual void Killed(float recentDamage, float maxHealth) = 0;
	virtual void WindChanged(float heading, float speed) = 0;
	virtual void ExtractionRateChanged(float speed) = 0;
	virtual void RockUnit(const Vec3& rockDir) = 0;
	virtual void HitByWeapon(const Vec3& hitDir, int weaponDefId, float& inoutDamage) = 0;
	virtual void SetSFXOccupy(int curTerrainType) = 0;
	virtual void QueryLandingPads(std::vector<int>& outPieces) = 0;
	virtual void BeginTransport(float transporteeModelHeight) = 0;
	virtual int QueryTransport(float transporteeModelHeight) = 0;
	virtual void TransportPickup(int transporteeId) = 0;
	virtual void TransportDrop(int transporteeId, const Vec3& pos) = 0;
	virtual void StartBuilding(float heading, float pitch) = 0;   // builders
	virtual int QueryNanoPiece() = 0;                              // returns a script piece, -1 = none
	virtual int QueryBuildInfo() = 0;                              // returns a script piece, -1 = none
	virtual void Destroy() = 0;
	virtual void StartMoving(bool reversing) = 0;
	virtual void StopMoving() = 0;
	virtual void StartUnload() = 0;
	virtual void EndTransport() = 0;
	virtual void StartBuilding() = 0;                              // factories
	virtual void StopBuilding() = 0;
	virtual void Falling() = 0;
	virtual void Landed() = 0;
	virtual void Activate() = 0;
	virtual void Deactivate() = 0;
	virtual void MoveRate(int curRate) = 0;
	virtual void FireWeapon(int weaponNum) = 0;
	virtual void EndBurst(int weaponNum) = 0;
	virtual int QueryWeapon(int weaponNum) = 0;
	virtual void AimWeapon(int weaponNum, float heading, float pitch) = 0;
	virtual void AimShieldWeapon(int weaponNum) = 0;
	virtual int AimFromWeapon(int weaponNum) = 0;
	virtual void Shot(int weaponNum) = 0;
	virtual bool BlockShot(int weaponNum, int targetUnitId, bool userTarget) = 0;
	virtual float TargetWeight(int weaponNum, int targetUnitId) = 0;
	virtual void AnimFinished(AnimType type, int piece, int axis) = 0;

	// Everything synced this script holds: piece transforms, animations, state.
	virtual void HashState(StateSink& sink) const;

protected:
	bool MoveToward(float& cur, float dest, float speed);
	bool TurnToward(float& cur, float dest, float speed);
	bool ScaleToward(float& cur, float dest, float speed);
	bool DoSpin(float& cur, float dest, float& speed, float accel, int divisor);
	bool TickMoveAnim(int tickRate, int lmp, AnimInfo& ai);
	bool TickTurnAnim(int tickRate, int lmp, AnimInfo& ai);
	bool TickSpinAnim(int tickRate, int lmp, AnimInfo& ai);
	bool TickScaleAnim(int tickRate, int lmp, AnimInfo& ai);

	int FindAnim(AnimType type, int piece, int axis) const;      // index into anims_, -1 = none
	void RemoveAnim(AnimType type, int animIndex);
	void AddAnim(AnimType type, int piece, int axis, float speed, float dest, float accel);

	virtual void ShowScriptError(const std::string& msg);
	void ShowUnitScriptError(const std::string& msg);
	void Emit(ScriptEvent::Type type, int a = 0, int b = 0, int c = 0, int d = 0, const std::string& name = std::string());
	bool UnitInfo(int unitId, ScriptUnitInfo& out) const;
	int StoredValue(int val, bool& found) const;
	void StoreValue(int val, int param);

	UnitScriptEngine* engine_;
	int unitId_;
	std::vector<AnimInfo> anims_;
	SYNC_ONLY(uint32_t syncChecksum_ = 0;)   // CUnitScript::checksum: every animation after each of its ticks
	std::vector<AnimInfo> doneAnims_;
	bool busy_ = false;
	bool hasSetSFXOccupy_ = false;
	bool hasRockUnit_ = false;
	bool hasStartBuilding_ = false;
	ScriptUnitState state_;
};

// CNullUnitScript: a unit without a (COB) script. Every callin does nothing.
class NullUnitScript : public CUnitScript {
public:
	using CUnitScript::CUnitScript;
	void RawCall(int) override {}
	void Create() override {}
	void Killed(float, float) override;
	void WindChanged(float, float) override {}
	void ExtractionRateChanged(float) override {}
	void RockUnit(const Vec3&) override {}
	void HitByWeapon(const Vec3&, int, float&) override {}
	void SetSFXOccupy(int) override {}
	void QueryLandingPads(std::vector<int>&) override {}
	void BeginTransport(float) override {}
	int QueryTransport(float) override { return -1; }
	void TransportPickup(int) override {}
	void TransportDrop(int, const Vec3&) override {}
	void StartBuilding(float, float) override {}
	int QueryNanoPiece() override { return -1; }
	int QueryBuildInfo() override { return -1; }
	void Destroy() override {}
	void StartMoving(bool) override {}
	void StopMoving() override {}
	void StartUnload() override {}
	void EndTransport() override {}
	void StartBuilding() override {}
	void StopBuilding() override {}
	void Falling() override {}
	void Landed() override {}
	void Activate() override {}
	void Deactivate() override {}
	void MoveRate(int) override {}
	void FireWeapon(int) override {}
	void EndBurst(int) override {}
	int QueryWeapon(int) override { return -1; }
	void AimWeapon(int, float, float) override {}
	void AimShieldWeapon(int) override {}
	int AimFromWeapon(int) override { return -1; }
	void Shot(int) override {}
	bool BlockShot(int, int, bool) override { return false; }
	float TargetWeight(int, int) override { return 1.0f; }
	void AnimFinished(AnimType, int, int) override {}
};

// The COB files and model piece trees of a game, loaded once and shared by the
// scripts of a simulation. Names are lower-case paths as the engine's VFS sees
// them ("scripts/units/armck.cob", "objects3d/units/armck.s3o").
class ScriptLibrary {
public:
	ScriptLibrary();
	~ScriptLibrary();

	// A compiled script. Returns false with a reason if the bytes are not a
	// usable COB file.
	bool AddCobFile(std::string_view name, std::string_view bytes, std::string& error);
	bool AddModel(ModelDef model, std::string& error);
	// barsim.model_pieces.v1 (see sim/oracle/export_scripts.py)
	bool LoadModelsJson(const Json& root, std::string& error);
	bool LoadModelsJsonText(std::string_view text, std::string& error);

	CobFile* FindCobFile(std::string_view name);
	const ModelDef* FindModel(std::string_view name) const;

	// NOT RECOIL: stand-in bookkeeping for BAR's unit_script gadget. The gadget
	// runs a Lua script for every unit definition whose script name matches a
	// .lua file under scripts/, also when the definition names a .cob file
	// ("corlab.cob" -> "corlab.lua"). The sim cannot run Lua and runs the .cob
	// twin; this records which script names are shadowed that way, so the sim
	// can stand in for what differs (factory.cpp, UnitDef::scriptedFactory).
	// barsim.scripts_index.v1 as written by sim/oracle/export_scripts.py: every
	// unit entry with "luaShadowsCob" true marks its "script".
	bool LoadScriptsIndexJsonText(std::string_view text, std::string& error);
	void AddLuaShadow(std::string_view scriptName, std::string_view luaFile);
	// The Lua file BAR runs in place of this (.cob) script name, or null.
	const std::string* LuaShadow(std::string_view scriptName) const;
	size_t LuaShadowCount() const { return luaShadows_.size(); }
	size_t ModelCount() const { return models_.size(); }

	static std::string Lower(std::string_view s);
	// "scripts/Units/ARMCK.cob" -> "scripts/units/armck.cob"; "Units/ARMCK.s3o" -> "objects3d/units/armck.s3o"
	static std::string ScriptKey(std::string_view scriptName);
	static std::string ModelKey(std::string_view modelName);

private:
	std::map<std::string, std::unique_ptr<CobFile>, std::less<>> cobFiles_;
	std::map<std::string, ModelDef, std::less<>> models_;
	std::map<std::string, std::string, std::less<>> luaShadows_;    // script key -> Lua file
};

// CUnitScriptEngine plus what Recoil keeps in globals around it (the COB
// engine, the script of every unit). One per simulation.
class UnitScriptEngine {
public:
	UnitScriptEngine();
	~UnitScriptEngine();
	UnitScriptEngine(const UnitScriptEngine&) = delete;
	UnitScriptEngine& operator=(const UnitScriptEngine&) = delete;

	// Drops every script and thread. `host` may be null (a host that knows nothing).
	void Init(UnitScriptHost* host);
	void SetLibrary(std::shared_ptr<ScriptLibrary> library) { library_ = std::move(library); }
	ScriptLibrary* Library() { return library_.get(); }
	bool HasLibrary() const { return library_ != nullptr; }

	// CUnitScriptFactory::CreateScript: a COB instance when the script file is
	// known, a null script otherwise. The model gives the script its pieces.
	// Does not run anything; call Create() on the result as CUnit::PostInit does.
	CUnitScript* CreateScript(int unitId, std::string_view scriptName, std::string_view modelName);
	// CLuaUnitScript::CreateScript: `script` (made by a host, for this engine
	// and unit) takes the place of the unit's script, which is destroyed with
	// its threads and animations; pieces and unit state carry over. Null when
	// the unit has no script (no script library).
	CUnitScript* ReplaceScript(int unitId, std::unique_ptr<CUnitScript> script);
	// Removes the unit's script and its threads without running callbacks.
	void DestroyScript(int unitId);
	CUnitScript* GetScript(int unitId);
	const CUnitScript* GetScript(int unitId) const;
	size_t ScriptCount() const { return scriptCount_; }
	size_t CobScriptCount() const;

	// CUnitScriptEngine::Tick: runs the COB threads, then every animating
	// script's animations, then tells waiting threads which animations ended.
	void Tick(int deltaTime);

	// animating list (CUnitScriptEngine::AddInstance / RemoveInstance)
	void AddInstance(CUnitScript* instance);
	void RemoveInstance(CUnitScript* instance);

	// Threads for the animations (null: none). Every script's are its own.
	void SetWorkers(WorkerPool* workers) { workers_ = workers; }

	CobEngine& Cob() { return *cobEngine_; }
	const CobEngine& Cob() const { return *cobEngine_; }
	UnitScriptHost& Host() { return *host_; }
	ScriptStats& Stats() { return stats_; }
	const ScriptStats& Stats() const { return stats_; }
	void ReportEvent(const ScriptEvent& event);

	// Digest input for the sim's state hash: every script in unit id order,
	// the animating list, every thread and the scheduler queues.
	void HashState(StateSink& sink) const;

private:
	UnitScriptHost defaultHost_;
	UnitScriptHost* host_ = &defaultHost_;
	std::shared_ptr<ScriptLibrary> library_;
	std::unique_ptr<CobEngine> cobEngine_;
	std::vector<std::unique_ptr<CUnitScript>> scripts_;   // indexed by unit id
	size_t scriptCount_ = 0;
	std::vector<CUnitScript*> animating_;
	CUnitScript* currentScript_ = nullptr;
	ScriptStats stats_;
	WorkerPool* workers_ = nullptr;
};

}  // namespace barsim
