// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// LuaSyncedRead's queries about a unit's model pieces as its script has them:
// GetUnitPiecePosition, GetUnitPiecePosDir, GetUnitPieceMatrix. A Sim without
// a script library has no models; they answer nothing then.
#include "host_impl.h"

#include "barsim/unit_script.h"

namespace barsim::lua {

namespace {

inline Sim& S(lua_State* L) { return *LuaHost::Impl::Get(L)->sim; }

void PushVec3(lua_State* L, const Vec3& v) {
	lua_pushnumber(L, v.x);
	lua_pushnumber(L, v.y);
	lua_pushnumber(L, v.z);
}

// ParseObjectConstLocalModelPiece: argument 2, counted from 1
LocalModel* ParsePiece(lua_State* L, const Unit*& u, int& piece) {
	u = lua_isnumber(L, 1) ? S(L).GetUnit(LuaToInt(L, 1)) : nullptr;
	if (u == nullptr) return nullptr;
	CUnitScript* script = S(L).UnitScript(u->id);
	if (script == nullptr) return nullptr;
	piece = LuaMinusOne(luaL_checkint(L, 2));
	if (piece < 0 || piece >= int(script->localModel.pieces.size())) return nullptr;
	return &script->localModel;
}

int GetUnitPiecePosition(lua_State* L) {
	const Unit* u = nullptr;
	int piece = 0;
	LocalModel* lm = ParsePiece(L, u, piece);
	if (lm == nullptr) return 0;
	PushVec3(L, lm->GetAbsolutePos(piece));
	return 3;
}

int GetUnitPiecePosDir(lua_State* L) {
	const Unit* u = nullptr;
	int piece = 0;
	LocalModel* lm = ParsePiece(L, u, piece);
	if (lm == nullptr) return 0;
	Vec3 pos, dir;
	lm->GetEmitDirPos(piece, pos, dir);
	// CSolidObject::GetObjectSpacePos / GetObjectSpaceVec
	PushVec3(L, u->pos + (u->frontdir * pos.z) + (u->rightdir * pos.x) + (u->updir * pos.y));
	PushVec3(L, (u->frontdir * dir.z) + (u->rightdir * dir.x) + (u->updir * dir.y));
	return 6;
}

int GetUnitPieceMatrix(lua_State* L) {
	const Unit* u = nullptr;
	int piece = 0;
	LocalModel* lm = ParsePiece(L, u, piece);
	if (lm == nullptr) return 0;
	const float* m = lm->GetModelSpaceMatrix(piece);
	for (int i = 0; i < 16; ++i) lua_pushnumber(L, m[i]);
	return 16;
}

}  // namespace

void LuaHost::Impl::RegisterPieceApi() {
	lua_getglobal(L, "Spring");
	const auto reg = [this](const char* name, lua_CFunction fn) {
		lua_pushstring(L, name);
		lua_pushcfunction(L, fn);
		lua_rawset(L, -3);
	};
	reg("GetUnitPiecePosition", GetUnitPiecePosition);
	reg("GetUnitPiecePosDir", GetUnitPiecePosDir);
	reg("GetUnitPieceMatrix", GetUnitPieceMatrix);
	lua_pop(L, 1);
}

}  // namespace barsim::lua
