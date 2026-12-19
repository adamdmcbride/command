// BAR native simulation core (GPL v2 or later).
//
// What a lockstep order (lockstep/wire.h: opaque bytes) means to this
// simulation: one action of one player, encoded and decoded with every length
// and number checked, and applied with the player's rights checked. Nothing a
// peer can send may crash the simulation or reach another player's units.
//
//   u8 kind, then
//   UnitOrders      varint n, n x u16 unit id; i32 command id; u8 options;
//                   u8 number of parameters, that many f32
//   ShareResources  u8 to team, f32 metal, f32 energy
//   GiveUnits       u8 to team, varint n, n x u16 unit id
//   ShareLevel      f32 metal level, f32 energy level
//   LuaMessage      text (Spring.SendLuaRulesMsg of the player's interface, or
//                   of a Lua AI his machine runs: STAI)
//   Resign          nothing
//   AiPacket        text: a packet of a native Skirmish AI his machine runs
//                   (BARb: NETMSG_AICOMMAND, AISHARE, STARTPOS as the JSON of
//                   sim/ai_host's PacketText), for a team he leads
//   Take            nothing (Recoil's /take: what allied teams without a player own)
//   Presence        u8 away (1) or here (0): the player's interface says whether anybody
//                   is at it (BAR's cmd_idle_players hears it from its unsynced half)
//   StartPosition   u8 ready state (0..4), f32 x, f32 z: where he places his
//                   team's start in the pregame (NETMSG_STARTPOS; BAR's gadgets
//                   decide whether it is taken)
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "barsim/sim.h"
#include "lockstep/wire.h"

namespace barsim {

struct PlayerAction {
	enum class Kind : uint8_t { UnitOrders = 1, ShareResources = 2, GiveUnits = 3, ShareLevel = 4, LuaMessage = 5, Resign = 6, AiPacket = 7, Take = 8, Presence = 9, StartPosition = 10 };
	static constexpr size_t MAX_UNITS = 4096;
	static constexpr size_t MAX_MESSAGE = 4096;
	// a parameter is a position, an id or a tag; all are exact below this
	static constexpr float MAX_PARAM = 16777216.0f;

	Kind kind = Kind::UnitOrders;
	std::vector<int> units;
	Command command;
	int toTeam = 0;
	float metal = 0.0f, energy = 0.0f;
	std::string message;                   // LuaMessage, AiPacket
	bool away = false;                          // Presence
	int ready = 0;                         // StartPosition (with metal = x, energy = z)

	static PlayerAction Order(std::vector<int> units, const Command& command);
};

// False when the action is over a limit (nothing is appended).
bool EncodeAction(const PlayerAction& action, lockstep::Bytes& out);
// False unless the bytes are exactly one action within the limits: finite
// parameters, no engine-internal option bit, ids in range.
bool DecodeAction(const uint8_t* data, size_t size, PlayerAction& out);

// What the rest of the game does with an action the Sim alone cannot (the Lua
// host); the defaults do it without Lua.
class PlayerActionHost {
public:
	virtual ~PlayerActionHost() = default;
	virtual void ActingPlayer(int player) { (void)player; }
	virtual void ShareResources(Sim& sim, int fromTeam, int toTeam, float metal, float energy);
	virtual void ShareLevel(Sim& sim, int team, float metal, float energy);
	virtual void LuaMessage(int player, const std::string& message) { (void)player; (void)message; }
	virtual void AiPacket(int player, const std::string& packet) { (void)player; (void)packet; }
	virtual void Resigned(int player) { (void)player; }
	// Whether anybody is at `player`'s interface (BAR's AFK rules: an ally away
	// takes no resources or units and may be taken); nothing by default
	virtual void Presence(int player, bool away) { (void)player; (void)away; }
	// Whether a player who is here and has not resigned plays `team` (Recoil's /take
	// takes allied teams with none: a player who left, or an AI's); none by default
	virtual bool TeamHasPlayer(int team) const { (void)team; return false; }
	// NETMSG_STARTPOS of `player` for his `team`: whether it was taken
	virtual bool StartPosition(int player, int team, int ready, float x, float z) { (void)player; (void)team; (void)ready; (void)x; (void)z; return false; }
};

// Applies what `player`, who plays `team` (-1: nobody's, an observer or one who
// resigned), asked for. Orders reach the team's own units only. Answers how many
// units took the order, or 1 / 0 for the rest.
int ApplyAction(Sim& sim, PlayerActionHost& host, int player, int team, const PlayerAction& action);

}  // namespace barsim
