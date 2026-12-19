// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// HAPFS part 2 (lane M, R-0277): Recoil's PathDataTypes.h. PathNode,
// lessCost, PathNodeBuffer, PathNodeStateBuffer, PathPriorityQueue. The queue
// is a std::priority_queue over a std::vector instead of Recoil's fixed
// PathVector: the same std::push_heap / pop_heap calls on the same sequence,
// so the same order. Nothing reads this header yet.
#pragma once

#include <algorithm>
#include <cstdint>
#include <queue>
#include <tuple>
#include <vector>

#include "barsim/hapfs_constants.h"

namespace barsim::hapfs {

struct UShort2 { uint16_t x = 0, y = 0; };
struct Short2 { int16_t x = 0, y = 0; };

/// represents either a single square (PF) or a block of squares (PE)
struct PathNode {
	float fCost = 0.0f;
	float gCost = 0.0f;
	int nodeNum = 0;
	UShort2 nodePos;
	bool exitOnly = false;

	bool operator <  (const PathNode& pn) const { return (fCost < pn.fCost); }
	bool operator >  (const PathNode& pn) const { return (fCost > pn.fCost); }
	bool operator == (const PathNode& pn) const { return (nodeNum == pn.nodeNum); }
};

/// functor to define node priority; the sorting is stable. When fCosts are the
/// same, the node closest to the goal goes first (hCost == fCost - gCost, so
/// the gCost comparison is inverted)
struct lessCost {
	bool operator() (const PathNode* lhs, const PathNode* rhs) const {
		return std::tie(lhs->fCost, rhs->gCost, lhs->nodeNum) > std::tie(rhs->fCost, lhs->gCost, rhs->nodeNum);
	}
};

struct PathNodeBuffer {
	PathNodeBuffer() : buffer(MAX_SEARCHED_NODES) { Clear(); }
	void Clear() {
		std::fill(buffer.begin(), buffer.end(), PathNode{});
		SetSize(0);
	}
	void SetSize(unsigned int i) { idx = i; }
	unsigned int GetSize() const { return idx; }
	const PathNode* GetNode(unsigned int i) const { return &buffer[i]; }
	      PathNode* GetNode(unsigned int i)       { return &buffer[i]; }
private:
	/// index of the most recently added node
	unsigned int idx = 0;
	std::vector<PathNode> buffer;
};

struct PathNodeStateBuffer {
	PathNodeStateBuffer() { Clear(); }

	unsigned int GetSize() const { return unsigned(fCost.size()); }

	void Resize(const Int2& bufRes, const Int2& mapRes) {
		ps = {mapRes.x / bufRes.x, mapRes.y / bufRes.y};
		br = bufRes;
		mr = mapRes;

		fCost.resize(size_t(br.x * br.y), PATHCOST_INFINITY);
		gCost.resize(size_t(br.x * br.y), PATHCOST_INFINITY);
		nodeMask.resize(size_t(br.x * br.y), 0);
		nodeLinksObsoleteFlags.resize(size_t(br.x * br.y), 0);
	}

	void Clear() {
		fCost.clear();
		gCost.clear();
		nodeMask.clear();
		nodeLinksObsoleteFlags.clear();
		peNodeOffsets.clear();
		extraCosts[1].clear();
		extraCosts[0].clear();
		extraCostsOverlay[1] = nullptr;
		extraCostsOverlay[0] = nullptr;
		maxCosts[NODE_COST_F] = 0.0f;
		maxCosts[NODE_COST_G] = 0.0f;
		maxCosts[NODE_COST_H] = 0.0f;
		ps = {0, 0};
		br = {0, 0};
		mr = {0, 0};
		er[1] = {1, 1};
		er[0] = {1, 1};
	}

	void ClearSquare(int idx) {
		fCost[size_t(idx)] = PATHCOST_INFINITY;
		gCost[size_t(idx)] = PATHCOST_INFINITY;
		// clear all bits except PATHOPT_OBSOLETE
		nodeMask[size_t(idx)] &= PATHOPT_OBSOLETE;
	}

	void SetMaxCost(unsigned int t, float c) { maxCosts[t] = c; }
	float GetMaxCost(unsigned int t) const { return maxCosts[t]; }

	/// `xhm` and `zhm` are always passed in heightmap coordinates
	float GetNodeExtraCost(unsigned int xhm, unsigned int zhm, bool synced) const {
		// downsample factor
		const Int2 dsf = {mr.x / er[synced].x, mr.y / er[synced].y};
		const float* eco = nullptr;
		const float* ecd = nullptr;

		if ((eco = extraCostsOverlay[synced]) != nullptr)
			return eco[(zhm / unsigned(dsf.y)) * unsigned(er[synced].x) + (xhm / unsigned(dsf.x))];
		// null if vector is empty
		if ((ecd = extraCosts[synced].empty() ? nullptr : extraCosts[synced].data()) != nullptr)
			return ecd[(zhm / unsigned(ps.y)) * unsigned(br.x) + (xhm / unsigned(ps.x))];

		return 0.0f;
	}

	const float* GetNodeExtraCosts(bool synced) const { return extraCostsOverlay[synced]; }

	void SetNodeExtraCost(unsigned int xhm, unsigned int zhm, float cost, bool synced) {
		auto& ecv = extraCosts[synced];
		if (ecv.empty()) ecv.resize(size_t(br.x * br.y), 0.0f);   // alloc on-demand
		ecv[(zhm / unsigned(ps.y)) * unsigned(br.x) + (xhm / unsigned(ps.x))] = cost;
	}

	void SetNodeExtraCosts(const float* costs, unsigned int sx, unsigned int sz, bool synced) {
		extraCostsOverlay[synced] = costs;
		er[synced].x = int(sx);
		er[synced].y = int(sz);
	}

	std::vector<float> fCost;
	std::vector<float> gCost;
	/// bitmask of PATHOPT_{OPEN, ..., OBSOLETE} flags
	std::vector<std::uint8_t> nodeMask;
	/// flag certain node directions as obsolete
	std::vector<std::uint8_t> nodeLinksObsoleteFlags;
	/// for the PE, the best accessible offset (from a block's center) per
	/// path type: peNodeOffsets[pathType][blockIdx]
	std::vector<std::vector<Short2>> peNodeOffsets;

private:
	// overlay-cost modifiers for nodes ([true] synced, [false] unsynced)
	std::vector<float> extraCosts[2];
	// if non-null, these override the respective extraCosts vector
	const float* extraCostsOverlay[2] = {nullptr, nullptr};

	float maxCosts[3] = {0.0f, 0.0f, 0.0f};
	Int2 ps;      ///< patch size (1 for PF, BLOCK_SIZE for PE)
	Int2 br;      ///< buffer resolution (mr / ps)
	Int2 mr;      ///< heightmap resolution (mapDims.map{x,y})
	Int2 er[2];   ///< extraCosts resolution
};

class PathPriorityQueue : public std::priority_queue<PathNode*, std::vector<PathNode*>, lessCost> {
public:
	PathPriorityQueue() { c.reserve(MAX_SEARCHED_NODES); }
	/// faster than "while (!q.empty()) { q.pop(); }"
	void Clear() { c.clear(); }
};

}  // namespace barsim::hapfs
