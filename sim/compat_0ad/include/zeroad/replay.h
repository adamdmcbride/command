// Command Engine: 0 A.D. compatibility layer. GPL v2 or later.
//
// Reads a 0 A.D. replay (replays/<version>/<date>_<n>/commands.txt):
//   start <json>            match settings, map, mods, engine version
//   turn <n> <length ms>    one simulation turn
//   cmd <player> <json>     a command issued in that turn
//   end
//   hash <hex>              full state hash after the turn
//   hash-quick <hex>        quick state hash after the turn
// The hashes are what a compatible simulation must reproduce, turn by turn.
#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "barsim/json.h"

namespace zeroad {

struct ReplayCommand {
	int player = 0;
	std::string json;     // as written, for exact re-serialisation
	barsim::Json parsed;
};

struct ReplayTurn {
	int number = 0;
	int lengthMs = 0;
	std::vector<ReplayCommand> commands;
	std::string hash;       // empty when the turn has none
	bool quickHash = false; // "hash-quick" rather than "hash"
};

struct Replay {
	std::string startJson;
	barsim::Json start;
	std::vector<ReplayTurn> turns;

	std::string EngineVersion() const { return start.Str("engine_version", ""); }
	std::string Map() const { return start.Str("map", ""); }
};

// Returns false and fills `error` (with a line number) on malformed input.
bool ParseReplay(std::string_view text, Replay& out, std::string& error);

}  // namespace zeroad
