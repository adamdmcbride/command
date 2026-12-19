// BAR native simulation core (GPL v2 or later).
#include "barsim/command_units.h"

#include "command_shield_power.inc"

namespace barsim {
namespace {

// scripts/Units/corlab.lua and coralab.lua (BAR test-30013; factory.cpp says how they run)
constexpr ScriptedFactory kCorlab = {30, true, "door1", "crane1",
	{-17.0f, 10.0f}, {0.0f, 17.0f}, {21.0f, 42.0f}, {2.0f, 20.0f}, {40.0f, 10.0f}, {2.0f, 10.0f}, {20.0f, 20.0f}};
constexpr ScriptedFactory kCoralab = {52};

// scripts/Units/ARMCOM_lus.lua: ruparm, axis 1, in the walk's keyframes "Frame:4" .. "Frame:52",
// StopWalking, StartBuilding and Restore
constexpr ScriptedArm kCommanderArm = {
	{{21.424041f, 98.073542f}, {16.696394f, 141.829407f}, {12.622570f, 122.214735f}, {12.782766f, 4.805883f},
	{13.904138f, 33.641183f}, {16.947865f, 91.311783f}, {22.234335f, 158.594124f}, {27.520808f, 158.594175f},
	{29.923749f, 72.088224f}, {28.884286f, 31.183878f}, {26.384334f, 74.998551f}, {23.351554f, 90.983396f},
	{21.424041f, 57.825406f}},
	{24.693159f, 39.648544f}, {-55.0f, 390.0f}, {0.0f, 95.0f}};

bool IsLuaScript(const std::string& s) {
	return s.size() >= 4 && (s.compare(s.size() - 4, 4, ".lua") == 0 || s.compare(s.size() - 4, 4, ".LUA") == 0);
}

}  // namespace

void GiveCommandUnits(DefTable& defs) {
	for (UnitDef& ud : defs.unitDefs) {
		if (ud.name == "corlab") ud.scriptedFactory = &kCorlab;
		if (ud.name == "coralab") ud.scriptedFactory = &kCoralab;
		if (IsLuaScript(ud.scriptName)) ud.scriptedArm = &kCommanderArm;
	}
	for (WeaponDef& wd : defs.combat.weaponDefs) {
		for (const auto& row : kBarShieldStartingPower) {
			if (wd.isShield && wd.name == row.name) { wd.shieldStartingPower = row.power; break; }
		}
	}
}

PlanetGame CommandPlanetGame() {
	return {{"armcom", "corcom", "legcom"}, {"armdecom", "cordecom", "legdecom"}, "vp", {
		{"c", "cor", "cormex", "corsolar", "corlab", "corvp", "corllt", "corsy", "cortide", "corfrt",
			{"corck", "corak", "corstorm"}, {"corcv", "corgator", "corraid"}, {"corcs", "coresupp", "coresupp"}},
		{"", "", "armmex", "armsolar", "armlab", "armvp", "armllt", "armsy", "armtide", "armfrt",
			{"armck", "armpw", "armrock"}, {"armcv", "armflash", "armstump"}, {"armcs", "armdecade", "armdecade"}}}};
}

}  // namespace barsim
