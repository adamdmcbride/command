// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Team resources: Recoil's CTeam (rts/Sim/Misc/Team.cpp) and the part of
// CTeamHandler that runs it. Statements are kept in Recoil's order: a team's
// numbers are running float sums, so the order of the additions is part of
// the result.
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

bool Team::UseMetal(float amount) {
	if (res.metal < amount) return false;

	res.metal -= amount;
	resExpense.metal += amount;
	return true;
}

bool Team::UseEnergy(float amount) {
	if (res.energy < amount) return false;

	res.energy -= amount;
	resExpense.energy += amount;
	return true;
}

void Team::AddMetal(float amount, bool useIncomeMultiplier) {
	if (useIncomeMultiplier) amount *= incomeMultiplier;

	res.metal += amount;
	resIncome.metal += amount;

	if (res.metal <= resStorage.metal) return;

	// what does not fit is held back and offered to allies at the next team update
	(frameExcess ? resExcessThisFrame : resDelayedShare).metal += (res.metal - resStorage.metal);
	res.metal = resStorage.metal;
}

void Team::AddEnergy(float amount, bool useIncomeMultiplier) {
	if (useIncomeMultiplier) amount *= incomeMultiplier;

	res.energy += amount;
	resIncome.energy += amount;

	if (res.energy > resStorage.energy) {
		(frameExcess ? resExcessThisFrame : resDelayedShare).energy += (res.energy - resStorage.energy);
		res.energy = resStorage.energy;
	}
}

void Team::AddResources(SResourcePack amount, bool useIncomeMultiplier) {
	if (useIncomeMultiplier) amount *= incomeMultiplier;

	res += amount;
	resIncome += amount;

	for (int i = 0; i < SResourcePack::MAX_RESOURCES; ++i) {
		if (res[i] <= resStorage[i]) continue;

		(frameExcess ? resExcessThisFrame : resDelayedShare)[i] += (res[i] - resStorage[i]);
		res[i] = resStorage[i];
	}
}

// All or nothing: if either resource is short, neither is taken.
bool Team::UseResources(const SResourcePack& amount) {
	if (!HaveResources(amount)) return false;

	res -= amount;
	resExpense += amount;
	return true;
}

void Team::ResetResourceState() {
	resPrevPull.metal = resPull.metal;         resPull.metal = 0.0f;
	resPrevIncome.metal = resIncome.metal;     resIncome.metal = 0.0f;
	resPrevExpense.metal = resExpense.metal;   resExpense.metal = 0.0f;
	resPrevPull.energy = resPull.energy;       resPull.energy = 0.0f;
	resPrevIncome.energy = resIncome.energy;   resIncome.energy = 0.0f;
	resPrevExpense.energy = resExpense.energy; resExpense.energy = 0.0f;

	resPrevSent.metal = resSent.metal;             resSent.metal = 0.0f;
	resPrevReceived.metal = resReceived.metal;     resReceived.metal = 0.0f;
	resPrevSent.energy = resSent.energy;           resSent.energy = 0.0f;
	resPrevReceived.energy = resReceived.energy;   resReceived.energy = 0.0f;
}

Team& Sim::TeamRef(int team) {
	if (size_t(team) >= teams_.size()) {
		const size_t old = teams_.size();
		teams_.resize(size_t(team) + 1);
		for (size_t i = old; i < teams_.size(); ++i) {
			teams_[i].teamNum = int(i);
			teams_[i].frameExcess = EngineAtLeast(kEngine2026_09_03);
		}
	}
	return teams_[size_t(team)];
}

const Team* Sim::GetTeam(int team) const {
	if (team < 0 || size_t(team) >= teams_.size() || !teams_[size_t(team)].active) return nullptr;
	return &teams_[size_t(team)];
}

std::vector<int> Sim::TeamIds() const {
	std::vector<int> ids;
	for (const Team& t : teams_) {
		if (t.active) ids.push_back(t.teamNum);
	}
	return ids;
}

const std::vector<int>& Sim::ActiveAllyTeams() {
	// (a key of everything it is made from; a match has a handful of teams)
	uint64_t key = 1469598103934665603ull;
	const auto mix = [&key](int v) { key = (key ^ uint64_t(uint32_t(v))) * 1099511628211ull; };
	for (const Team& t : teams_) {
		if (!t.active) continue;
		mix(t.teamNum);
		mix(AllyTeamOf(t.teamNum));
	}
	if (key != activeAllyTeamsKey_) {
		activeAllyTeamsKey_ = key;
		activeAllyTeams_.clear();
		for (const Team& t : teams_) {
			if (!t.active) continue;
			const int at = AllyTeamOf(t.teamNum);
			if (std::find(activeAllyTeams_.begin(), activeAllyTeams_.end(), at) == activeAllyTeams_.end()) activeAllyTeams_.push_back(at);
		}
		std::sort(activeAllyTeams_.begin(), activeAllyTeams_.end());
	}
	return activeAllyTeams_;
}

int Sim::AllyTeamOf(int team) const {
	return (allyOfTeam_.empty() || team < 0 || team > 255) ? team : allyOfTeam_[size_t(team)];
}

bool Sim::AddTeam(int team) {
	if (!ready_ || team < 0 || team > 255) return false;
	TeamRef(team).active = true;
	return true;
}

// Spring.SetTeamResource: "m"/"e" set the current amount (never above
// storage), "ms"/"es" set the storage (and cut the current amount down to it).
bool Sim::SetTeamResource(int team, std::string_view what, float value) {
	if (!AddTeam(team) || !(value == value)) return false;
	Team& t = TeamRef(team);
	value = std::max(0.0f, value);
	if (what == "m" || what == "metal") {
		t.res.metal = std::min(t.resStorage.metal, value);
	} else if (what == "e" || what == "energy") {
		t.res.energy = std::min(t.resStorage.energy, value);
	} else if (what == "ms" || what == "metalStorage") {
		t.resStorage.metal = value;
		t.res.metal = std::min(t.res.metal, t.resStorage.metal);
	} else if (what == "es" || what == "energyStorage") {
		t.resStorage.energy = value;
		t.res.energy = std::min(t.res.energy, t.resStorage.energy);
	} else {
		return false;
	}
	return true;
}

// Spring.SetTeamShareLevel: the fraction of storage above which the team
// gives its surplus to allies.
bool Sim::SetTeamShareLevel(int team, std::string_view what, float level) {
	if (!AddTeam(team) || !(level == level)) return false;
	Team& t = TeamRef(team);
	level = Clamp(level, 0.0f, 1.0f);
	if (what == "m" || what == "metal") {
		t.resShare.metal = level;
	} else if (what == "e" || what == "energy") {
		t.resShare.energy = level;
	} else {
		return false;
	}
	return true;
}

bool Sim::SetTeamMaxUnits(int team, int maxUnits) {
	if (!AddTeam(team) || maxUnits < 0) return false;
	teams_[size_t(team)].maxUnits = maxUnits;
	return true;
}

bool Sim::SetTeamState(int team, const Team& state) {
	if (!AddTeam(team)) return false;
	Team& t = TeamRef(team);
	t = state;
	t.teamNum = team;
	t.active = true;
	return true;
}

// Spring.AddTeamResource / UseTeamResource: straight to the team, no unit
// involved. A use is recorded as pull whether or not it succeeds.
bool Sim::AddTeamResource(int team, std::string_view what, float amount) {
	if (!AddTeam(team) || !(amount == amount)) return false;
	Team& t = TeamRef(team);
	amount = std::max(0.0f, amount);
	if (what == "m" || what == "metal") { t.AddResources({amount, 0.0f}); return true; }
	if (what == "e" || what == "energy") { t.AddResources({0.0f, amount}); return true; }
	return false;
}

bool Sim::UseTeamResource(int team, std::string_view what, float amount) {
	if (!AddTeam(team) || !(amount == amount)) return false;
	Team& t = TeamRef(team);
	amount = std::max(0.0f, amount);
	if (what == "m" || what == "metal") { t.resPull.metal += amount; return t.UseResources({amount, 0.0f}); }
	if (what == "e" || what == "energy") { t.resPull.energy += amount; return t.UseResources({0.0f, amount}); }
	return false;
}

// CTeam::Died(normalDeath = true). The players of the team become spectators
// (a host's business: the core has no players).
bool Sim::KillTeam(int team, int gaiaTeam) {
	if (team < 0 || size_t(team) >= teams_.size() || !teams_[size_t(team)].active) return false;
	// (LuaSyncedCtrl::KillTeam: Gaia cannot be killed)
	if (team == gaiaTeam) return false;
	Team& dead = teams_[size_t(team)];
	if (dead.isDead) return false;

	if (listener_ != nullptr) listener_->TeamDied(team);

	// CTeamHandler::UpdateTeamUnitLimitsOnDeath: increase the unit limit of
	// each remaining team in the dead team's ally team
	{
		// the number of remaining (non-dead) teams in the ally team, including this one
		unsigned int numRemainingActiveTeams = 0;
		for (const Team& t : teams_) {
			if (!t.active || AllyTeamOf(t.teamNum) != AllyTeamOf(team)) continue;
			if (t.isDead) continue;
			numRemainingActiveTeams++;
		}
		if (numRemainingActiveTeams == 1) {
			// no more zombie unit production after death
			dead.maxUnits = 0;
		} else if (dead.maxUnits != 0) {
			for (Team& t : teams_) {
				if (!t.active || t.teamNum == team) continue;
				if (AllyTeamOf(t.teamNum) != AllyTeamOf(team)) continue;
				if (t.isDead) continue;
				t.maxUnits = int((unsigned(t.maxUnits) * numRemainingActiveTeams) / (numRemainingActiveTeams - 1));
			}
			dead.maxUnits = 0;
		}
	}

	dead.isDead = true;
	gameResult_.teamDeaths.push_back({team, frame_, inFrameStart_});
	return true;
}

// CGame::GameEnd
bool Sim::GameOver(const std::vector<int>& winningAllyTeams) {
	if (gameResult_.over) return false;
	gameResult_.over = true;
	gameResult_.frame = frame_;
	gameResult_.atFrameStart = inFrameStart_;
	gameResult_.winningAllyTeams = winningAllyTeams;
	if (listener_ != nullptr) listener_->GameOver(winningAllyTeams);
	return true;
}

// CTeam::SlowUpdate: take in what overflowed since the last update, give the
// surplus above the share level to allied teams that have room, and lose
// whatever is still above storage.
void Sim::TeamSlowUpdate(Team& team) {
	const int teamNum = team.teamNum;

	float eShare = 0.0f;
	float mShare = 0.0f;

	// how much the allied teams can take in all
	for (size_t a = 0; a < teams_.size(); ++a) {
		const Team& other = teams_[a];
		if (!other.active) continue;

		if ((int(a) != teamNum) && (AllyTeamOf(teamNum) == AllyTeamOf(int(a)))) {
			if (other.isDead) continue;

			eShare += std::max(0.0f, (other.resStorage.energy * 0.99f) - other.res.energy);
			mShare += std::max(0.0f, (other.resStorage.metal * 0.99f) - other.res.metal);
		}
	}

	TeamStatistics& currentStats = team.CurrentStats();
	currentStats.metalProduced += team.resPrevIncome.metal;
	currentStats.energyProduced += team.resPrevIncome.energy;
	currentStats.metalUsed += team.resPrevExpense.metal;
	currentStats.energyUsed += team.resPrevExpense.energy;

	team.res.metal += team.resDelayedShare.metal;   team.resDelayedShare.metal = 0.0f;
	team.res.energy += team.resDelayedShare.energy; team.resDelayedShare.energy = 0.0f;

	// everything above the share level is on offer
	const float eExcess = std::max(0.0f, team.res.energy - (team.resStorage.energy * team.resShare.energy));
	const float mExcess = std::max(0.0f, team.res.metal - (team.resStorage.metal * team.resShare.metal));

	float de = 0.0f;
	float dm = 0.0f;
	if (eShare > 0.0f) { de = std::min(1.0f, eExcess / eShare); }
	if (mShare > 0.0f) { dm = std::min(1.0f, mExcess / mShare); }

	if (rules_.nativeExcessSharing) {
		for (size_t a = 0; a < teams_.size(); ++a) {
			Team& other = teams_[a];
			if (!other.active) continue;

			if ((int(a) != teamNum) && (AllyTeamOf(teamNum) == AllyTeamOf(int(a)))) {
				if (other.isDead) continue;

				// clamped on both sides: rounding can make the share slightly
				// larger than what the team has
				const float edif = std::clamp(((other.resStorage.energy * 0.99f) - other.res.energy) * de, 0.0f, team.res.energy);
				const float mdif = std::clamp(((other.resStorage.metal * 0.99f) - other.res.metal) * dm, 0.0f, team.res.metal);

				team.res.energy -= edif;     other.res.energy += edif;
				team.resSent.energy += edif; other.resReceived.energy += edif;
				team.res.metal -= mdif;      other.res.metal += mdif;
				team.resSent.metal += mdif;  other.resReceived.metal += mdif;

				currentStats.energySent += edif; other.CurrentStats().energyReceived += edif;
				currentStats.metalSent += mdif;  other.CurrentStats().metalReceived += mdif;
			}
		}
	}

	// what is still above storage is lost
	if (team.res.metal > team.resStorage.metal) {
		team.resPrevExcess.metal = (team.res.metal - team.resStorage.metal);
		currentStats.metalExcess += team.resPrevExcess.metal;
		team.res.metal = team.resStorage.metal;
	} else {
		team.resPrevExcess.metal = 0;
	}
	if (team.res.energy > team.resStorage.energy) {
		team.resPrevExcess.energy = (team.res.energy - team.resStorage.energy);
		currentStats.energyExcess += team.resPrevExcess.energy;
		team.res.energy = team.resStorage.energy;
	} else {
		team.resPrevExcess.energy = 0;
	}

	if (team.nextHistoryEntry <= frame_) {
		currentStats.frame = frame_;
		// (a copy first: push_back moves the entries)
		const TeamStatistics entry = currentStats;
		team.statHistory.push_back(entry);

		team.nextHistoryEntry = frame_ + (TeamStatistics::STATS_PERIOD * GAME_SPEED);
		team.CurrentStats().frame = team.nextHistoryEntry;
	}
}

// CTeamHandler::HandleFrameExcess (UPSTREAM-SYNC 3f7e6497b, 2026.09.03): the frame's excess of
// every team goes to gadget:ResourceExcess; unless a gadget takes it over, it is held for the
// next team update as before.
void Sim::HandleFrameExcess() {
	Listener::TeamExcesses excesses;
	excesses.reserve(teams_.size());
	for (const Team& t : teams_) excesses.emplace_back(t.teamNum, t.resExcessThisFrame);
	if (listener_ == nullptr || !listener_->ResourceExcess(excesses)) {
		for (Team& t : teams_) t.resDelayedShare += t.resExcessThisFrame;
	}
	for (Team& t : teams_) t.resExcessThisFrame = SResourcePack();
}

// CTeamHandler::GameFrame: every team closes its interval first, then each
// one shares in team order (so a low-numbered team's gift is visible to the
// teams after it in the same update).
void Sim::TeamHandlerGameFrame(int frameNum) {
	if (EngineAtLeast(kEngine2026_09_03)) HandleFrameExcess();
	if ((frameNum % TEAM_SLOWUPDATE_RATE) != 0) return;

	for (Team& t : teams_) {
		if (t.active) t.ResetResourceState();
	}
	for (Team& t : teams_) {
		if (t.active) TeamSlowUpdate(t);
	}
}

}  // namespace barsim
