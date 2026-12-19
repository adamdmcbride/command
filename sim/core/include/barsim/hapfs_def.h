// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// HAPFS part 3 (lane M, R-0277): Recoil's PathFinderDef.h/.cpp: what a
// search looks for (CPathFinderDef: goal, radius, heuristic) and where it may
// look (CCircularSearchConstraint, CRectangularSearchConstraint). Nothing
// reads this header yet.
#pragma once

#include <cstdint>

#include "barsim/hapfs_constants.h"
#include "barsim/path.h"

namespace barsim::hapfs {

class PathFinderDef {
public:
	PathFinderDef(const Vec3& startPos, const Vec3& goalPos, float goalRadius, float sqGoalDistance);
	virtual ~PathFinderDef() = default;

	bool WithinConstraints(const Int2 square) const { return WithinConstraints(uint32_t(square.x), uint32_t(square.y)); }
	virtual bool WithinConstraints(uint32_t xSquare, uint32_t zSquare) const = 0;

	void DisableConstraint(bool b) { constraintDisabled = b; }
	void AllowRawPathSearch(bool b) { allowRawPath = b; }
	void AllowDefPathSearch(bool b) { allowDefPath = b; }

	// returns true when the square is within our defined range of the goal
	bool IsGoal(uint32_t squareX, uint32_t squareZ) const;
	// whether the goal is inaccessible: the goal area is "small" and
	// structure-blocked (CMoveMath::IsBlocked & BLOCK_STRUCTURE, which is the
	// mask HAPFS passes; the native blocking map has no other bits)
	bool IsGoalBlocked(const MoveDef& moveDef, const PathFinder& blocking) const;
	float Heuristic(uint32_t srcSquareX, uint32_t srcSquareZ, uint32_t tgtSquareX, uint32_t tgtSquareZ, uint32_t blockSize) const;
	float Heuristic(uint32_t srcSquareX, uint32_t srcSquareZ, uint32_t blockSize) const {
		return Heuristic(srcSquareX, srcSquareZ, goalSquareX, goalSquareZ, blockSize);
	}
	Int2 GoalSquareOffset(uint32_t blockSize) const;

	// world-space start and goal positions
	Vec3 wsStartPos;
	Vec3 wsGoalPos;

	float sqGoalRadius;
	float maxRawPathLen;
	float minRawSpeedMod = 0.0f;

	// if true, do not need to generate any waypoints
	bool startInGoalRadius = false;
	bool constraintDisabled = false;
	bool skipSubSearches = false;
	bool testMobile = true;
	bool needPath = true;
	// if true, units will not even try to move if their max-res PF goal is
	// inside (or surrounded by) an impassable region; false mirrors the PE
	bool exactPath = false;
	bool allowRawPath = false;
	bool allowDefPath = true;
	bool dirIndependent = true;
	bool synced = true;
	bool useVerifiedStartBlock = false;

	// heightmap-coors
	uint32_t startSquareX, startSquareZ;
	uint32_t goalSquareX, goalSquareZ;
};

class CircularSearchConstraint : public PathFinderDef {
public:
	explicit CircularSearchConstraint(const Vec3& start = Vec3(), const Vec3& goal = Vec3(), float goalRadius = 0.0f,
	                                  float searchSize = 0.0f, uint32_t extraSize = 0);

	// tests if a square is inside the circular constrained area defined by the
	// start and goal positions (only saves CPU under certain conditions and
	// destroys admissibility)
	bool WithinConstraints(uint32_t xSquare, uint32_t zSquare) const override {
		const int dx = int(halfWayX - xSquare);
		const int dz = int(halfWayZ - zSquare);
		return (constraintDisabled || (uint32_t(dx * dx + dz * dz) <= searchRadiusSq));
	}

private:
	uint32_t halfWayX = 0;
	uint32_t halfWayZ = 0;
	uint32_t searchRadiusSq = 0;
};

class RectangularSearchConstraint : public PathFinderDef {
public:
	// startPos and goalPos are in world space
	RectangularSearchConstraint(const Vec3 startPos, const Vec3 goalPos, float sqRadius, uint32_t blockSize);

	bool WithinConstraints(uint32_t xSquare, uint32_t zSquare) const override {
		if (Inside(startBlockRect, xSquare, zSquare)) return true;
		if (Inside(goalBlockRect, xSquare, zSquare)) return true;
		return constraintDisabled;
	}

private:
	struct Rect { int x1 = 0, z1 = 0, x2 = 0, z2 = 0; };
	// SRectangle::Inside: min inclusive, max exclusive
	static bool Inside(const Rect& r, uint32_t x, uint32_t z) { return int(x) >= r.x1 && int(x) < r.x2 && int(z) >= r.z1 && int(z) < r.z2; }
	Rect startBlockRect;
	Rect goalBlockRect;
};

}  // namespace barsim::hapfs
