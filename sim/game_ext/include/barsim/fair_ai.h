// BAR native simulation: a fair computer opponent (AI-FAIR). GPL v2 or later, as sim/.
//
// Command's own "Easy (fair)" opponent. Its shape follows godot-open-rts's
// SimpleClairvoyantAI (MIT, Lampe Games; design only, no code taken): separate
// economy, defence, offence and scouting parts that each only *request* what
// they want; one budget grants the requests in priority order (economy, then
// defence, then offence) and stops at the first it cannot pay for, so it never
// plans more than the team can pay; battlegroups gather until they have N units
// and then attack the nearest enemy they know of, then the next player. A few
// numbers (FairAISettings) set how strong it is.
//
// It is fair, unlike open-rts's AI and BAR's SimpleAI:
//   - it acts only through Sim::GiveOrder, the call a player's orders reach the
//     sim through (build, produce, move, fight, guard, repair), for its own
//     units; it never creates units or touches a team's resources;
//   - it knows of enemies only what its ally team sees (line of sight or radar)
//     or has seen (structures it remembers until it sees they are gone), plus
//     what every player knows: the map, its metal and the start positions
//     (here: the point opposite its own start);
//   - it plays BAR's real units: the commander and constructors build metal
//     extractors on the map's metal spots, solar collectors or wind generators,
//     a factory and light laser towers; the factory makes constructors, a
//     scout and the army.
//
// Every decision is made from the sim's synced state, in unit creation or id
// order, with no clock, no unordered container and no random draw: the same
// match gives the same orders on every machine and thread count. What it keeps
// between frames is hashed (Sim::ComputerPlayer::HashState). Off unless a host
// adds it (Sim::AddComputerPlayer).
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "barsim/sim.h"

namespace barsim {

struct FairAISettings {
	int workers = 2;             // constructors besides the commander
	int extractors = 6;          // metal extractors (nearest free metal spots first)
	int defences = 2;            // light laser towers in front of the base
	int battlegroups = 2;        // attacking groups at once
	int unitsPerGroup = 5;       // a group attacks once it has this many
	int scouts = 1;
	int factoryKind = 0;         // 0 = bot lab, 1 = vehicle plant
	int thinkEvery = 15;         // frames between decisions
	float planAhead = 8.0f;      // seconds of income the budget counts on
	float expandRadius = 2400.0f;  // farthest metal spot from the base it builds on
	float commanderLeash = 1100.0f; // the commander builds no farther than this from the base
	// it grows as a player would: every `growEvery` frames two more extractors,
	// one more constructor (up to 8), tower (up to 6) and unit per group (up to
	// twice the start); 0 = never
	int growEvery = 30 * 120;
	int gaiaTeam = -1;           // never an enemy
	// "easy" (default) or "medium"; false for another name
	static bool ForLevel(const std::string& level, FairAISettings& out);
};

class FairAI final : public Sim::ComputerPlayer {
public:
	FairAI(int team, const FairAISettings& settings) : team_(team), s_(settings) {}
	void GameFrame(Sim& sim) override;
	void HashState(StateSink& sink) const override;

	int TeamId() const { return team_; }
	// What it did so far, for tests and reports (not part of the decisions)
	struct Counters {
		int thinks = 0;
		int buildOrders = 0;      // structures ordered
		int refusedOrders = 0;    // GiveOrder said no
		int produceOrders = 0;    // factory entries
		int attackOrders = 0;     // fight orders of attacking groups
		int scoutOrders = 0;
		int groupsLaunched = 0;
	};
	const Counters& Stats() const { return stats_; }
	bool Ready() const { return ready_; }
	std::string Describe() const;    // one line: faction, base, groups

private:
	struct Spot { float x = 0, z = 0, worth = 0; float bx = 0, by = 0, bz = 0; bool hasSite = false; };
	struct Group { int id = 0; bool attacking = false; int targetTeam = -1; int lastOrderFrame = -100000; Vec3 target; std::vector<int> units; };
	struct Remembered { int team = -1; Vec3 pos; };
	struct SpotTry { int attempts = 0; int retryFrame = 0; };

	void Init(Sim& sim);
	void Think(Sim& sim);
	void FindSpots(Sim& sim);

	int team_;
	FairAISettings s_;
	FairAISettings now_;        // s_ grown to this frame (Think)
	bool ready_ = false;
	bool failed_ = false;        // no faction found: plays nothing
	int faction_ = -1;
	// the faction's units (definition ids, -1 = not in this match's data)
	int commanderDef_ = -1, mexDef_ = -1, solarDef_ = -1, windDef_ = -1, towerDef_ = -1;
	int factoryDef_ = -1, conDef_ = -1, scoutDef_ = -1;
	std::vector<int> armyDefs_;
	Vec3 base_, enemyGuess_, gather_;
	int facing_ = 0;
	std::vector<Spot> spots_;
	std::map<int, SpotTry> spotTries_;
	std::vector<Group> groups_;
	int nextGroupId_ = 1;
	std::vector<int> scouts_;
	int scoutCursor_ = 0;
	int armyCursor_ = 0;
	std::map<int, Remembered> seen_;   // enemy structures by unit id
	Counters stats_;
};

}  // namespace barsim
