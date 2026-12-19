// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// HAPFS part 3 (lane M, R-0277): Recoil's PathFinderDef.cpp.
#include "barsim/hapfs_def.h"

#include <algorithm>
#include <cstdlib>

namespace barsim::hapfs {

namespace {

constexpr float MAX_RAW_PATH_LEN = 1.8e19f;  // math::sqrt(std::numeric_limits<float>::max())

// float -> uint32_t as C++ converts (Recoil assigns floats to uint32_t squares)
uint32_t ToSquareU(float v) { return uint32_t(v / float(SQUARE_SIZE)); }

}  // namespace

PathFinderDef::PathFinderDef(const Vec3& startPos, const Vec3& goalPos, float goalRadius, float sqGoalDistance)
	: wsStartPos(startPos)
	, wsGoalPos(goalPos)
	, sqGoalRadius(goalRadius * goalRadius)
	, maxRawPathLen(MAX_RAW_PATH_LEN) {
	startSquareX = ToSquareU(wsStartPos.x);
	startSquareZ = ToSquareU(wsStartPos.z);
	goalSquareX = ToSquareU(wsGoalPos.x);
	goalSquareZ = ToSquareU(wsGoalPos.z);

	// make sure that the goal can be reached with 2-square resolution
	sqGoalRadius = std::max(sqGoalRadius, float(SQUARE_SIZE * SQUARE_SIZE) * 2.0f);
	startInGoalRadius = (sqGoalRadius >= sqGoalDistance);
}

bool PathFinderDef::IsGoal(uint32_t squareX, uint32_t squareZ) const {
	// SquareToFloat3(x, z): (x * SQUARE_SIZE, height, z * SQUARE_SIZE); 2D distance
	const Vec3 p(float(squareX * SQUARE_SIZE), 0.0f, float(squareZ * SQUARE_SIZE));
	return (p.SqDistance2D(wsGoalPos) <= sqGoalRadius);
}

// distance to the goal center in heightmap squares
float PathFinderDef::Heuristic(uint32_t srcSquareX, uint32_t srcSquareZ, uint32_t tgtSquareX, uint32_t tgtSquareZ, uint32_t blockSize) const {
	(void)blockSize;
	const float dx = float(std::abs(int(srcSquareX) - int(tgtSquareX)));
	const float dz = float(std::abs(int(srcSquareZ) - int(tgtSquareZ)));

	// grid is 8-connected, so use octile distance metric
	constexpr float C1 = (1.0f    / float(PATH_NODE_SPACING));
	constexpr float C2 = (1.4142f / float(PATH_NODE_SPACING)) - (2.0f * C1);

	return ((dx + dz) * C1 + std::min(dx, dz) * C2);
}

bool PathFinderDef::IsGoalBlocked(const MoveDef& moveDef, const PathFinder& blocking) const {
	const float r0 = float(SQUARE_SIZE * SQUARE_SIZE) * 4.0f;   // same as (SQUARE_SIZE*2)^2
	const float r1 = float(((moveDef.xsize * SQUARE_SIZE) >> 1) * ((moveDef.zsize * SQUARE_SIZE) >> 1)) * 1.5f;

	if (sqGoalRadius >= r0 && sqGoalRadius > r1) return false;

	// CMoveMath::IsBlocked(moveDef, pos): the footprint around the goal square
	const int xmid = int(wsGoalPos.x / float(SQUARE_SIZE));
	const int zmid = int(wsGoalPos.z / float(SQUARE_SIZE));
	return !blocking.StructureFree(moveDef, xmid, zmid);
}

Int2 PathFinderDef::GoalSquareOffset(uint32_t blockSize) const {
	const uint32_t blockPixelSize = blockSize * SQUARE_SIZE;
	Int2 offset;
	offset.x = int((unsigned(wsGoalPos.x) % blockPixelSize) / SQUARE_SIZE);
	offset.y = int((unsigned(wsGoalPos.z) % blockPixelSize) / SQUARE_SIZE);
	return offset;
}

CircularSearchConstraint::CircularSearchConstraint(const Vec3& start, const Vec3& goal, float goalRadius, float searchSize, uint32_t extraSize)
	: PathFinderDef(start, goal, goalRadius, start.SqDistance2D(goal)) {
	// calculate the center and radius of the constrained area
	const uint32_t startX = ToSquareU(start.x);
	const uint32_t startZ = ToSquareU(start.z);
	const Vec3 halfWay = (start + goal) * 0.5f;

	halfWayX = ToSquareU(halfWay.x);
	halfWayZ = ToSquareU(halfWay.z);

	const int dx = int(startX - halfWayX);
	const int dz = int(startZ - halfWayZ);

	searchRadiusSq  = uint32_t(dx * dx + dz * dz);
	searchRadiusSq  = uint32_t(float(searchRadiusSq) * (searchSize * searchSize));
	searchRadiusSq += extraSize;
}

RectangularSearchConstraint::RectangularSearchConstraint(const Vec3 startPos, const Vec3 goalPos, float sqRadius, uint32_t blockSize)
	: PathFinderDef(startPos, goalPos, 0.0f, startPos.SqDistance2D(goalPos)) {
	sqGoalRadius = std::max(sqRadius, sqGoalRadius);

	// the rectangular areas containing {start,goal}Pos (nodes are
	// constrained to these when a PE uses the max-res PF to cache costs)
	uint32_t startBlockX = ToSquareU(startPos.x);
	uint32_t startBlockZ = ToSquareU(startPos.z);
	uint32_t  goalBlockX = ToSquareU(goalPos.x);
	uint32_t  goalBlockZ = ToSquareU(goalPos.z);

	// align to PE-grid
	startBlockX -= (startBlockX % blockSize);
	startBlockZ -= (startBlockZ % blockSize);
	 goalBlockX -= ( goalBlockX % blockSize);
	 goalBlockZ -= ( goalBlockZ % blockSize);

	startBlockRect = {int(startBlockX), int(startBlockZ), int(startBlockX + blockSize), int(startBlockZ + blockSize)};
	goalBlockRect = {int(goalBlockX), int(goalBlockZ), int(goalBlockX + blockSize), int(goalBlockZ + blockSize)};
}

}  // namespace barsim::hapfs
