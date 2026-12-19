// Optional static navigation lattice for spherical terrain. Nodes are in file
// order. The queue breaks ties by node ID to keep every CPU's wave deterministic.
#pragma once
#include "barsim/planet.h"
#include "barsim/fmath.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <queue>
#include <set>
#include <tuple>

namespace barsim {

struct PlanetVoxelGraph {
	using Key = std::array<int,3>;
	struct Node {
		Key cell;
		uint8_t cost;
		uint32_t mask;
		std::array<int,26> neighbor;
		std::array<int,6> incoming;
	};
	inline static constexpr Key offset[26] = {
		{0,1,0},{0,-1,0},{1,0,0},{-1,0,0},{0,0,1},{0,0,-1},
		{1,1,0},{-1,1,0},{1,-1,0},{-1,-1,0},{0,1,1},{0,-1,1},{1,0,1},{-1,0,1},
		{0,1,-1},{0,-1,-1},{1,0,-1},{-1,0,-1},{1,1,1},{-1,1,1},{1,-1,1},{-1,-1,1},
		{1,1,-1},{-1,1,-1},{1,-1,-1},{-1,-1,-1}
	};
	float spacing;
	uint32_t movement;
	std::vector<Node> nodes;

	using Region = std::pair<uint16_t,uint16_t>;  // sector index, local connected component
	struct Border {
		Region destination;
		Key center;
	};
	std::vector<Region> regions;                 // one per fine node
	std::map<Region,std::vector<Border>> borders;
	uint32_t sectorCount = 0, sectorWidth = 0;

	static uint32_t U32(const uint8_t* p) { uint32_t v; std::memcpy(&v,p,4); return v; }
	static uint16_t U16(const uint8_t* p) { uint16_t v; std::memcpy(&v,p,2); return v; }
	static Key Coordinates(const uint8_t* p) {
		int16_t xyz[3]; std::memcpy(xyz,p,6);
		return {xyz[0],xyz[1],xyz[2]};
	}

	static size_t SectorBytes(const uint8_t* p, size_t left) {
		if (left < 56 || std::memcmp(p,"CEPSEC01",8)) return 0;
		const uint32_t sectors = U32(p+8), count = U32(p+12), arcs = U32(p+16);
		if (!sectors || sectors > 65535 || count > 1000000 || arcs > 4000000 || U32(p+20) != 20) return 0;
		const size_t size = 56 + size_t(sectors)*16 + size_t(arcs)*12 + size_t(count)*2;
		return size <= left ? size : 0;
	}

	bool ReadSectors(const uint8_t* data, size_t size) {
		if (!size || SectorBytes(data,size) != size || U32(data+12) != nodes.size()) return false;
		sectorCount = U32(data+8);
		sectorWidth = U32(data+20);
		const uint32_t arcs = U32(data+16);
		const uint8_t* table = data+56;
		const uint8_t* edges = table+16*sectorCount;
		const uint8_t* labels = edges+12*arcs;
		std::map<Key,uint16_t> index;
		Key previous{};
		uint32_t cursor = 0;
		for (uint32_t i=0; i<sectorCount; ++i) {
			const auto* row = table+16*i;
			const Key grid = Coordinates(row);
			const uint32_t count = U32(row+12);
			if ((i && grid <= previous) || U16(row+6) || U32(row+8) != cursor || count > arcs-cursor) return false;
			previous = grid; index.emplace(grid,uint16_t(i));
			cursor += count;
		}
		if (cursor != arcs) return false;
		std::set<Region> present;
		for (size_t i=0; i<nodes.size(); ++i) {
			Key grid = nodes[i].cell;
			for (int& x : grid) x = x < 0 ? -1-((-1-x)/int(sectorWidth)) : x/int(sectorWidth);
			const auto at = index.find(grid);
			if (at == index.end()) return false;
			regions.emplace_back(at->second,U16(labels+2*i));
			present.insert(regions.back());
		}
		using Arc = std::tuple<Region,Region,Key>;
		std::vector<Arc> forward, reverse;
		for (uint32_t i=0; i<sectorCount; ++i) {
			const auto* row = table+16*i;
			for (uint32_t j=0; j<U32(row+12); ++j) {
				const auto* arc = edges+12*(U32(row+8)+j);
				const Region from{uint16_t(i),U16(arc)}, to{U16(arc+2),U16(arc+4)};
				const Key center = Coordinates(arc+6);
				const int node = Find(center);
				if (from.first == to.first || !present.count(from) || !present.count(to) || node < 0 ||
				    (regions[node] != from && regions[node] != to)) return false;
				borders[from].push_back({to,center});
				forward.emplace_back(from,to,center);
				reverse.emplace_back(to,from,center);
			}
		}
		std::sort(forward.begin(),forward.end());
		std::sort(reverse.begin(),reverse.end());
		return forward == reverse;
	}

	std::vector<uint8_t> Corridor(int source, int goal, DVec3 order) const {
		if (regions.empty()) return {};
		const Region seed = regions[goal], agent = regions[source];
		struct Arrival { float cost; Region previous; };
		struct Step { Region region; Vec3 point; float cost; };
		std::map<Region,Arrival> arrivals{{seed,{0,seed}}};
		std::vector<Step> wave{{seed,{float(order.x),float(order.y),float(order.z)},0}};
		std::set<Key> claimed;
		bool first = true;
		while (!arrivals.count(agent) && !wave.empty()) {
			std::vector<Step> next;
			for (const auto& step : wave) {
				const auto found = borders.find(step.region);
				if (found == borders.end()) continue;
				for (const auto& edge : found->second) {
					if (!claimed.insert(edge.center).second && !first) continue;
					const auto [x,y,z] = edge.center;
					const Vec3 point{(x+0.5f)*spacing,(y+0.5f)*spacing,(z+0.5f)*spacing};
					const float cost = step.cost+std::sqrt((point-step.point).SqLength());
					auto it = arrivals.find(edge.destination);
					if (it != arrivals.end() && it->second.cost < cost) continue;
					arrivals[edge.destination] = {cost,step.region};
					next.push_back({edge.destination,point,cost});
				}
			}
			wave.swap(next);
			first = false;
		}
		std::vector<uint8_t> allowed(sectorCount);
		if (!arrivals.count(agent)) return allowed;
		Region r = agent;
		// A tie between coincident portals can form a cycle in malformed map data.
		for (size_t i=0; r != seed; ++i) {
			if (i >= arrivals.size()) return std::vector<uint8_t>(sectorCount);
			allowed[r.first] = 1;
			r = arrivals.at(r).previous;
		}
		allowed[seed.first] = 1;
		std::vector<uint8_t> visited(nodes.size());
		std::vector<int> fringe{goal};
		visited[goal] = 1;
		for (uint32_t depth=0; depth<sectorWidth; ++depth) {
			std::vector<int> next;
			for (int at : fringe) for (int k=0; k<6; ++k) {
				const int n = nodes[at].neighbor[k];
				if (n < 0 || visited[n]) continue;
				visited[n]=1; allowed[regions[n].first]=1; next.push_back(n);
			}
			fringe.swap(next);
		}
		return allowed;
	}

	int Find(Key key) const {
		auto it = std::lower_bound(nodes.begin(),nodes.end(),key,[](const Node& n, Key k) { return n.cell < k; });
		return it == nodes.end() || it->cell != key ? -1 : int(it-nodes.begin());
	}

	bool Read(const uint8_t* bytes, size_t size) {
		if (size < 24 || std::memcmp(bytes,"CEPNAV01",8)) return false;
		uint32_t count, stride;
		std::memcpy(&count,bytes+8,4); std::memcpy(&spacing,bytes+12,4);
		std::memcpy(&movement,bytes+16,4); std::memcpy(&stride,bytes+20,4);
		if (!count || count > 1000000 || !(spacing > 0) || !std::isfinite(spacing) ||
		    stride != 12 || size != 24+size_t(count)*12) return false;
		nodes.reserve(count);
		for (uint32_t i = 0; i < count; ++i) {
			const uint8_t* p = bytes+24+i*12;
			int16_t xyz[3];
			Node n{};
			std::memcpy(xyz,p,6);
			std::memcpy(&n.mask,p+8,4);
			n.cost = p[6]; n.cell = {xyz[0],xyz[1],xyz[2]}; n.neighbor.fill(-1); n.incoming.fill(-1);
			if (p[7] || n.mask >> 26 || !n.cost || (i && n.cell <= nodes.back().cell)) return false;
			nodes.push_back(n);
		}
		for (auto& n : nodes) for (int k = 0; k < 26; ++k) if (n.mask & (1u << k)) {
			const auto d = offset[k];
			n.neighbor[k] = Find({n.cell[0]+d[0],n.cell[1]+d[1],n.cell[2]+d[2]});
			if (n.neighbor[k] < 0) return false;
			if (k < 6) nodes[n.neighbor[k]].incoming[k^1] = int(&n-nodes.data());
		}
		return true;
	}

	int At(DVec3 point) const {
		Key key{};
		for (int k=0; k<3; ++k) {
			const double coordinate = std::floor(point[k]/spacing);
			if (!(coordinate >= -32768 && coordinate <= 32767)) return -1;
			key[k] = int(coordinate);
		}
		if (const int exact = Find(key); exact >= 0 || !regions.empty()) return exact;
		// Surface placements can straddle a lattice boundary along the ground normal.
		double best = std::numeric_limits<double>::infinity();
		int chosen = -1;
		for (const Key& d : offset) {
			const int id = Find({key[0]+d[0],key[1]+d[1],key[2]+d[2]});
			if (id < 0) continue;
			double squared = 0;
			for (int k=0; k<3; ++k) {
				const double delta = point[k]-(nodes[id].cell[k]+0.5)*spacing;
				squared += delta*delta;
			}
			if (squared < best) { best=squared; chosen=id; }
		}
		return chosen;
	}

	static float TravelTime(std::array<float,3> t, float speed) {
		std::sort(t.begin(),t.end());
		const auto [a,b,c] = t;
		float arrival = a+1.0f/speed;
		if (b < arrival) {
			const float disc = ((-b*b-a*a)+(b+b)*a)+2.0f/(speed*speed);
			arrival = (a+b+std::sqrt(std::max(0.0f,disc)))*0.5f;
		}
		if (c < arrival) {
			const float sum = (b+c)+a;
			const float disc = 4*(sum*sum)-12*((b*b+c*c)+a*a-1.0f/(speed*speed));
			arrival = (2*sum+std::sqrt(std::max(0.0f,disc)))/6.0f;
		}
		return arrival;
	}

	std::vector<float> Integrate(int goal, const std::vector<uint8_t>& allowed) const {
		const float infinity = std::numeric_limits<float>::infinity();
		std::vector<float> field(nodes.size(),infinity);
		if (!allowed.empty() && !allowed[regions[goal].first]) return field;
		std::vector<uint8_t> accepted(nodes.size());
		using Entry = std::pair<float,int>;
		std::priority_queue<Entry,std::vector<Entry>,std::greater<Entry>> front;
		front.emplace(0,goal); field[goal]=0;
		while (!front.empty()) {
			const auto [arrival, at] = front.top();
			front.pop();
			if (accepted[at] || arrival != field[at]) continue;
			accepted[at]=1;
			for (int k=0; k<6; ++k) {
				const int next = nodes[at].incoming[k];
				if (next < 0 || accepted[next] || (!allowed.empty() && !allowed[regions[next].first])) continue;
				const auto& n = nodes[next];
				std::array<float,3> axes{infinity,infinity,infinity};
				for (int j=0; j<6; ++j) {
					const int back = n.neighbor[j];
					if (back >= 0 && accepted[back]) axes[j/2] = std::min(axes[j/2], field[back]+nodes[back].cost);
				}
				const float value = TravelTime(axes,n.cost);
				// With another accepted axis the binary32 quadratic can round
				// upward. Only the most recent tentative value can be accepted.
				if (value != field[next]) {
					field[next] = value;
					front.emplace(value,next);
				}
			}
		}
		return field;
	}

	bool Direction(int at, const std::vector<float>& field, DVec3& out) const {
		if (!std::isfinite(field[at])) return false;
		Vec3 gradient;
		for (int k=0; k<26; ++k) {
			const int id = nodes[at].neighbor[k];
			if (id < 0 || !(field[id] < field[at])) continue;
			const auto d = offset[k];
			const float inv = float(1.0/std::sqrt(double(d[0]*d[0]+d[1]*d[1]+d[2]*d[2])));
			gradient += Vec3(float(d[0]),float(d[1]),float(d[2]))*(inv*(field[at]-field[id]));
		}
		const float length = std::sqrt(gradient.SqLength());
		if (!(length > 0)) return false;
		out = {gradient.x/length,gradient.y/length,gradient.z/length};
		return true;
	}
};
}
