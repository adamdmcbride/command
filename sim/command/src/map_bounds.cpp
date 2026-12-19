// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// CReadMap::UpdateHeightBounds: the map's lowest and highest ground. They
// follow a change of the heights one to two seconds later: a thirtieth of the
// map is looked through per frame, and the result counts from the next
// frame divisible by 30.
#include "commandsim/sim.h"

#include <algorithm>
#include <limits>

namespace commandsim {

void Sim::UpdateHeightBounds() {
	constexpr int PACING_PERIOD = GAME_SPEED;
	const int dataChunk = frame_ % PACING_PERIOD;

	if (dataChunk == 0) {
		if (processingHeightBounds_) {
			map_.currMinHeight = tempMinHeight_;
			map_.currMaxHeight = tempMaxHeight_;
		}

		processingHeightBounds_ = heightMapUpdated_;
		heightMapUpdated_ = false;
	}

	if (!processingHeightBounds_) return;

	if (dataChunk == 0) {
		tempMinHeight_ = std::numeric_limits<float>::max();
		tempMaxHeight_ = std::numeric_limits<float>::lowest();
	}

	const size_t total = map_.corner.size();
	const size_t idxBeg = size_t(dataChunk + 0) * total / size_t(PACING_PERIOD);
	const size_t idxEnd = size_t(dataChunk + 1) * total / size_t(PACING_PERIOD);
	for (size_t i = idxBeg; i < idxEnd; ++i) {
		tempMinHeight_ = std::min(tempMinHeight_, map_.corner[i]);
		tempMaxHeight_ = std::max(tempMaxHeight_, map_.corner[i]);
	}
}

// CUnit::TempHoldFire (CBuilder's SetRepairTarget, SetReclaimTarget,
// StartBuild, ...): a builder's weapons rest while it works, unless a gadget
// objects. Command's unit_allow_builder_hold_fire always does, which is also the
// answer without a listener (NOT RECOIL: there it is yes).
void Sim::TempHoldFire(Unit& u, int cmdID) {
	if (u.weapons.empty()) return;
	if (listener_ == nullptr || !listener_->AllowBuilderHoldFire(u.id, cmdID)) return;

	// block the {Slow}UpdateWeapons cycle
	u.onTempHoldFire = true;

	// clear current target (if any): AttackUnit(nullptr, false, false)
	UnitAttackUnitInternal(u, nullptr, false, false);
}

}  // namespace commandsim
