// Order overlapping spatial candidates by their most significant differing
// coordinate bit. Keep insertion order as the deterministic tie-breaker.
#pragma once
#include "barsim/fmath.h"

#include <algorithm>
#include <array>
#include <bit>
#include <vector>

namespace barsim {

class PlanetSpatialOrder {
	using Key = std::array<uint32_t,3>;
	struct Node { Key key; int id, first, second; };
	std::vector<Node> nodes;
	int root = -1;

	static int Difference(const Key& a, const Key& b) {
		int level = -1;
		for (int i=0; i<3; ++i) {
			const uint32_t delta = a[i]^b[i];
			if (delta) level = std::max(level,3*(31-std::countl_zero(delta))+2-i);
		}
		return level;
	}
public:
	void Insert(int id, Vec3 point) {
		const Key key{std::bit_cast<uint32_t>(point.x),std::bit_cast<uint32_t>(point.y),std::bit_cast<uint32_t>(point.z)};
		const int leaf = int(nodes.size());
		nodes.push_back({key,id,-1,-1});
		if (root < 0) { root = leaf; return; }
		int parent = -1, here = root;
		while (nodes[here].first >= 0) {
			const Node& n = nodes[here];
			const int a = Difference(key,nodes[n.first].key), b = Difference(key,nodes[n.second].key);
			if (a == b) break;
			parent = here;
			here = a < b ? n.first : n.second;
		}
		const int branch = int(nodes.size());
		nodes.push_back({nodes[here].key,-1,leaf,here});
		if (parent < 0) root = branch;
		else if (nodes[parent].first == here) nodes[parent].first = branch;
		else nodes[parent].second = branch;
	}

	template <class F> void Visit(F&& visit) const {
		if (root < 0) return;
		std::vector<int> stack{root};
		while (!stack.empty()) {
			const Node& n = nodes[stack.back()];
			stack.pop_back();
			if (n.first < 0) visit(n.id);
			else { stack.push_back(n.second); stack.push_back(n.first); }
		}
	}
};
}
