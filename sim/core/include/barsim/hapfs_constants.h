// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// HAPFS, Recoil's hierarchical A* pathfinder (Sim/Path/HAPFS), lane M of
// R-0277, part 1: its constants (PathConstants.h), same names and values.
// BAR runs QTPFS (modrules pathFinderSystem); HAPFS is ported so that a game
// that asks for it gets it. Nothing reads this header yet.
#pragma once

#include <limits>

#include "barsim/defs.h"

namespace barsim::hapfs {

struct Int2 { int x = 0, y = 0; };

constexpr float PATHCOST_INFINITY = std::numeric_limits<float>::infinity();

// NOTE:
//   PF and PE both use a PathNodeBuffer of size MAX_SEARCHED_NODES,
//   thus MAX_SEARCHED_NODES_{PF, PE} MUST be <= MAX_SEARCHED_NODES
constexpr unsigned int MAX_SEARCHED_NODES    = 65536U;
constexpr unsigned int MAX_SEARCHED_NODES_PF = MAX_SEARCHED_NODES;
constexpr unsigned int MAX_SEARCHED_NODES_PE = MAX_SEARCHED_NODES;

// PathManager distance thresholds (to use PF or PE)
constexpr float MAXRES_SEARCH_DISTANCE =  50.0f;
constexpr float MEDRES_SEARCH_DISTANCE = 200.0f;
// path-refinement lookahead distances (MED to MAX and LOW to MED)
constexpr float MAXRES_SEARCH_DISTANCE_EXT = (MAXRES_SEARCH_DISTANCE * 0.4f) * SQUARE_SIZE;
constexpr float MEDRES_SEARCH_DISTANCE_EXT = (MEDRES_SEARCH_DISTANCE * 0.4f) * SQUARE_SIZE;

// how many recursive refinement attempts NextWayPoint should make
constexpr unsigned int MAX_PATH_REFINEMENT_DEPTH = 4;

constexpr unsigned int PATHESTIMATOR_VERSION = 109;

constexpr unsigned int MEDRES_PE_BLOCKSIZE = 16;
constexpr unsigned int LOWRES_PE_BLOCKSIZE = 32;

constexpr unsigned int SQUARES_TO_UPDATE = 8000;
constexpr unsigned int MAX_SEARCHED_NODES_ON_REFINE = 8000;

constexpr unsigned int PATH_HEATMAP_XSCALE =  1; // wrt. mapDims.hmapx
constexpr unsigned int PATH_HEATMAP_ZSCALE =  1; // wrt. mapDims.hmapy
constexpr unsigned int PATH_FLOWMAP_XSCALE = 32; // wrt. mapDims.mapx
constexpr unsigned int PATH_FLOWMAP_ZSCALE = 32; // wrt. mapDims.mapy

// PE-only flags (indices)
constexpr unsigned int PATHDIR_LEFT       = 0; // +x (LEFT *TO* RIGHT)
constexpr unsigned int PATHDIR_LEFT_UP    = 1; // +x+z
constexpr unsigned int PATHDIR_UP         = 2; // +z (UP *TO* DOWN)
constexpr unsigned int PATHDIR_RIGHT_UP   = 3; // -x+z
constexpr unsigned int PATHDIR_RIGHT      = 4; // -x (RIGHT *TO* LEFT)
constexpr unsigned int PATHDIR_RIGHT_DOWN = 5; // -x-z
constexpr unsigned int PATHDIR_DOWN       = 6; // -z (DOWN *TO* UP)
constexpr unsigned int PATHDIR_LEFT_DOWN  = 7; // +x-z
constexpr unsigned int PATH_DIRECTIONS    = 8;

// Directional flags for direction masking
constexpr unsigned int PATHDIR_LEFT_MASK       = 0x01;
constexpr unsigned int PATHDIR_LEFT_UP_MASK    = 0x02;
constexpr unsigned int PATHDIR_UP_MASK         = 0x04;
constexpr unsigned int PATHDIR_RIGHT_UP_MASK   = 0x08;
constexpr unsigned int PATHDIR_RIGHT_MASK      = 0x10;
constexpr unsigned int PATHDIR_RIGHT_DOWN_MASK = 0x20;
constexpr unsigned int PATHDIR_DOWN_MASK       = 0x40;
constexpr unsigned int PATHDIR_LEFT_DOWN_MASK  = 0x80;
constexpr unsigned int PATH_DIRECTIONS_MASK    = 0xff;

// costs are bi-directional and only calculated for *half* the outgoing edges
// (while costs for the other four directions are stored at the adjacent
// vertices); this mask covers the four a block updates itself
constexpr unsigned int PATH_DIRECTIONS_HALF_MASK = 0x0f;

constexpr unsigned int PATHDIR_CARDINALS[4] = {PATHDIR_LEFT, PATHDIR_RIGHT, PATHDIR_UP, PATHDIR_DOWN};
constexpr unsigned int PATH_DIRECTION_VERTICES = PATH_DIRECTIONS;
constexpr unsigned int PATH_NODE_SPACING = 2;
static_assert(PATH_NODE_SPACING == 2, "");

// the changes in (x, z) when moving one step in a given direction
constexpr Int2 PE_DIRECTION_VECTORS[] = {
	{+1,  0}, {+1, +1}, { 0, +1}, {-1, +1}, {-1,  0}, {-1, -1}, { 0, -1}, {+1, -1},
};

constexpr int S = int(PATH_NODE_SPACING);
constexpr Int2 PF_DIRECTION_VECTORS_2D[] = {
	{ 0,      0     },
	{+1 * S,  0 * S}, // PATHOPT_LEFT
	{-1 * S,  0 * S}, // PATHOPT_RIGHT
	{ 0,      0     }, // PATHOPT_LEFT | PATHOPT_RIGHT
	{ 0 * S, +1 * S}, // PATHOPT_UP
	{+1 * S, +1 * S}, // PATHOPT_LEFT | PATHOPT_UP
	{-1 * S, +1 * S}, // PATHOPT_RIGHT | PATHOPT_UP
	{ 0,      0     }, // PATHOPT_LEFT | PATHOPT_RIGHT | PATHOPT_UP
	{ 0 * S, -1 * S}, // PATHOPT_DOWN
	{+1 * S, -1 * S}, // PATHOPT_LEFT | PATHOPT_DOWN
	{-1 * S, -1 * S}, // PATHOPT_RIGHT | PATHOPT_DOWN
	{0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0},
};

// PF and PE flags (used in nodeMask[])
constexpr unsigned int PATHOPT_LEFT      =   1; // +x
constexpr unsigned int PATHOPT_RIGHT     =   2; // -x
constexpr unsigned int PATHOPT_UP        =   4; // +z
constexpr unsigned int PATHOPT_DOWN      =   8; // -z
constexpr unsigned int PATHOPT_OPEN      =  16;
constexpr unsigned int PATHOPT_CLOSED    =  32;
constexpr unsigned int PATHOPT_BLOCKED   =  64;
constexpr unsigned int PATHOPT_OBSOLETE  = 128;
constexpr unsigned int PATHOPT_SIZE      = 255;

constexpr unsigned int PATHOPT_CARDINALS = (PATHOPT_RIGHT | PATHOPT_LEFT | PATHOPT_UP | PATHOPT_DOWN);

constexpr unsigned int DIR2OPT[] = {
	(PATHOPT_LEFT                ),
	(PATHOPT_LEFT  | PATHOPT_UP  ),
	(                PATHOPT_UP  ),
	(PATHOPT_RIGHT | PATHOPT_UP  ),
	(PATHOPT_RIGHT               ),
	(PATHOPT_RIGHT | PATHOPT_DOWN),
	(PATHOPT_DOWN                ),
	(PATHOPT_LEFT  | PATHOPT_DOWN),
};

constexpr unsigned int OPT2DIR[] = {
	0, PATHDIR_LEFT, PATHDIR_RIGHT, 0, PATHDIR_UP, PATHDIR_LEFT_UP, PATHDIR_RIGHT_UP, 0,
	PATHDIR_DOWN, PATHDIR_LEFT_DOWN, PATHDIR_RIGHT_DOWN, 0, 0, 0, 0, 0,
};

constexpr unsigned int PathDir2PathOpt(unsigned int pathDir)    { return DIR2OPT[pathDir]; }
constexpr unsigned int PathOpt2PathDir(unsigned int pathOptDir) { return OPT2DIR[pathOptDir]; }

// transition costs between vertices are bi-directional (cost(A-->B) ==
// cost(A<--B)) so only (PATH_DIRECTIONS >> 1) values are stored, unless the
// move class paths directionally (MoveDef::allowDirectionalPathing)
inline int GetBlockVertexOffset(const MoveDef& md, unsigned int pathDir, unsigned int numBlocks) {
	int bvo = int(pathDir);

	if (!md.allowDirectionalPathing) {
		switch (pathDir) {
			case PATHDIR_RIGHT:      { bvo = int(PATHDIR_LEFT    ) -                                                     int(PATH_DIRECTION_VERTICES); } break;
			case PATHDIR_RIGHT_DOWN: { bvo = int(PATHDIR_LEFT_UP ) - int(numBlocks * PATH_DIRECTION_VERTICES) - int(PATH_DIRECTION_VERTICES); } break;
			case PATHDIR_DOWN:       { bvo = int(PATHDIR_UP      ) - int(numBlocks * PATH_DIRECTION_VERTICES)                               ; } break;
			case PATHDIR_LEFT_DOWN:  { bvo = int(PATHDIR_RIGHT_UP) - int(numBlocks * PATH_DIRECTION_VERTICES) + int(PATH_DIRECTION_VERTICES); } break;
			default: {} break;
		}
	}

	return bvo;
}

enum {
	NODE_COST_F = 0,
	NODE_COST_G = 1,
	NODE_COST_H = 2,
};

}  // namespace barsim::hapfs
