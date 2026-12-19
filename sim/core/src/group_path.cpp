// BAR native simulation core (GPL v2 or later). See group_path.h.
#include "barsim/group_path.h"

#include <algorithm>
#include <limits>

#include "barsim/map.h"
#include "barsim/worker_pool.h"

namespace barsim {
namespace qtpfs {

namespace {

constexpr int BLOCK = int(QTPFS_MAP_DAMAGE_SIZE);
constexpr float INF_COST = QTPFS_POSITIVE_INFINITY;

inline float Dist(const float2& a, const float2& b) { return Sqrt(Square(a.x - b.x) + Square(a.y - b.y)); }
inline std::uint64_t Mix(std::uint64_t h, std::uint64_t v) {
	h = (h ^ v) * 0x9E3779B97F4A7C15ull;
	return h ^ (h >> 29);
}
inline int SquareOf(float v) { return ToInt(v / float(SQUARE_SIZE)); }
inline std::uint64_t Key(int layer, int cx, int cz) { return (std::uint64_t(std::uint32_t(layer)) << 40) | (std::uint64_t(std::uint32_t(cz) & 0xFFFFF) << 20) | (std::uint32_t(cx) & 0xFFFFF); }
// a leaf a group's route may begin or end in
inline bool Usable(const INode& n) { return !n.AllSquaresImpassable() && !n.IsExitOnly(); }

}  // namespace

void GroupPaths::Init(const Map* m, NodeLayers* l) {
	map = m;
	layers = l;
	blocksX = (m->mapx + BLOCK - 1) / BLOCK;
	blocksZ = (m->mapy + BLOCK - 1) / BLOCK;
	made = 0;
	fields.clear();
	spare.clear();
	counts = Counts();
}

void GroupPaths::Invalidate(const std::vector<NodeLayers::UpdatedRect>& rects) {
	if (fields.empty()) return;
	for (const NodeLayers::UpdatedRect& ur : rects) {
		const int bx1 = std::max(0, ur.rect.x1 / BLOCK), bz1 = std::max(0, ur.rect.z1 / BLOCK);
		const int bx2 = std::min(blocksX - 1, (ur.rect.x2 - 1) / BLOCK), bz2 = std::min(blocksZ - 1, (ur.rect.z2 - 1) / BLOCK);
		for (size_t i = 0; i < fields.size();) {
			Field& f = fields[i];
			bool hit = false;
			if (f.layer == ur.layerNum) {
				for (int z = bz1; z <= bz2 && !hit; ++z) {
					for (int x = bx1; x <= bx2 && !hit; ++x) {
						const size_t b = size_t(z) * size_t(blocksX) + size_t(x);
						hit = ((f.seen[b >> 6] >> (b & 63)) & 1u) != 0;
					}
				}
			}
			if (!hit) { ++i; continue; }
			++counts.dropped;
			spare.push_back(std::move(f));
			fields.erase(fields.begin() + std::ptrdiff_t(i));
		}
	}
}

int GroupPaths::Find(int layer, const Vec3& goal) const {
	const int x = SquareOf(goal.x), z = SquareOf(goal.z);
	for (size_t i = 0; i < fields.size(); ++i) {
		const Field& f = fields[i];
		if (f.layer == layer && std::abs(f.goalX - x) <= REACH && std::abs(f.goalZ - z) <= REACH) return int(i);
	}
	return -1;
}

void GroupPaths::Group(const std::vector<Request>& requests) {
	groups.clear();
	groupOf.assign(requests.size(), -1);
	left.clear();
	for (size_t i = 0; i < requests.size(); ++i) {
		if (Find(requests[i].layer, requests[i].goal) < 0) left.push_back(int(i));
	}
	const auto near = [&requests](int i, int k) {
		const Request& a = requests[size_t(i)];
		const Request& b = requests[size_t(k)];
		return a.layer == b.layer && std::abs(SquareOf(a.goal.x) - SquareOf(b.goal.x)) <= REACH && std::abs(SquareOf(a.goal.z) - SquareOf(b.goal.z)) <= REACH;
	};
	const auto gather = [&](int centre) {
		members.clear();
		for (int i : left) if (near(i, centre)) members.push_back(i);
	};
	while (left.size() >= MIN_GROUP) {
		gather(left.front());
		if (members.size() < MIN_GROUP) { left.erase(left.begin()); continue; }
		std::int64_t sx = 0, sz = 0;
		for (int i : members) { sx += SquareOf(requests[size_t(i)].goal.x); sz += SquareOf(requests[size_t(i)].goal.z); }
		sx /= std::int64_t(members.size());
		sz /= std::int64_t(members.size());
		int centre = -1;
		std::int64_t nearest = 0;
		for (int i : members) {
			const Request& r = requests[size_t(i)];
			const std::int64_t dx = SquareOf(r.goal.x) - sx, dz = SquareOf(r.goal.z) - sz, d = dx * dx + dz * dz;
			if (centre >= 0 && d >= nearest) continue;
			if (!Usable(*layers->GetLayer(r.layer).GetNode(std::uint32_t(SquareOf(r.goal.x)), std::uint32_t(SquareOf(r.goal.z))))) continue;
			centre = i;
			nearest = d;
		}
		if (centre < 0) { left.erase(left.begin()); continue; }
		gather(centre);
		if (members.size() < MIN_GROUP) { left.erase(left.begin()); continue; }
		for (int i : members) groupOf[size_t(i)] = int(groups.size());
		groups.push_back(centre);
		left.erase(std::remove_if(left.begin(), left.end(), [this](int i) { return groupOf[size_t(i)] >= 0; }), left.end());
	}
}

int GroupPaths::Entry(Field& f, std::uint32_t node) {
	if (node >= f.index.size()) f.index.resize(size_t(node) + 1, 0);
	if (f.index[node] == 0) {
		f.nodes.push_back({node, -1, INF_COST, float2{0.0f, 0.0f}, false, false});
		f.index[node] = std::uint32_t(f.nodes.size());
	}
	return int(f.index[node]) - 1;
}

// The leaf and what touches it: a change there is a change of the field.
void GroupPaths::Look(Field& f, const INode& n) {
	const int x1 = std::max(0, (n.xmin() - 1) / BLOCK), z1 = std::max(0, (n.zmin() - 1) / BLOCK);
	const int x2 = std::min(blocksX - 1, n.xmax() / BLOCK), z2 = std::min(blocksZ - 1, n.zmax() / BLOCK);
	for (int z = z1; z <= z2; ++z) {
		for (int x = x1; x <= x2; ++x) {
			const size_t b = size_t(z) * size_t(blocksX) + size_t(x);
			f.seen[b >> 6] |= std::uint64_t(1) << (b & 63);
		}
	}
}

// Never more than the way to where the first requests came from.
float GroupPaths::Guess(const Field& f, const float2& p) const {
	const float dx = std::max(0.0f, std::max(f.x1 - p.x, p.x - f.x2));
	const float dz = std::max(0.0f, std::max(f.z1 - p.y, p.y - f.z2));
	return Sqrt(dx * dx + dz * dz) * f.hMult;
}

int GroupPaths::Make(int frame, const std::vector<Request>& requests, int group) {
	const Request& first = requests[size_t(groups[size_t(group)])];
	NodeLayer& layer = layers->GetLayer(first.layer);
	const INode* goal = layer.GetNode(std::uint32_t(SquareOf(first.goal.x)), std::uint32_t(SquareOf(first.goal.z)));
	if (!Usable(*goal)) return -1;
	if (fields.size() >= FIELDS) {
		size_t oldest = 0;
		for (size_t i = 1; i < fields.size(); ++i) {
			if (fields[i].lastUsed < fields[oldest].lastUsed || (fields[i].lastUsed == fields[oldest].lastUsed && fields[i].id < fields[oldest].id)) oldest = i;
		}
		// (one that units are walking up to this frame stays)
		if (fields[oldest].lastUsed >= frame - 1) return -1;
		++counts.dropped;
		spare.push_back(std::move(fields[oldest]));
		fields.erase(fields.begin() + std::ptrdiff_t(oldest));
	}
	fields.emplace_back();
	if (!spare.empty()) { fields.back() = std::move(spare.back()); spare.pop_back(); }
	Field& f = fields.back();
	f.id = ++made;
	f.layer = first.layer;
	f.goalX = SquareOf(first.goal.x);
	f.goalZ = SquareOf(first.goal.z);
	f.lastUsed = frame;
	f.exhausted = false;
	f.hMult = 1.0f / layer.GetMaxRelSpeedMod();
	f.x1 = f.x2 = first.source.x;
	f.z1 = f.z2 = first.source.z;
	for (size_t i = 0; i < requests.size(); ++i) {
		if (groupOf[i] != group) continue;
		const Request& r = requests[i];
		f.x1 = std::min(f.x1, r.source.x); f.x2 = std::max(f.x2, r.source.x);
		f.z1 = std::min(f.z1, r.source.z); f.z2 = std::max(f.z2, r.source.z);
	}
	f.expansions = f.wanted = f.share = 0;
	f.digest = Mix(f.id, Key(f.layer, f.goalX, f.goalZ));
	f.index.assign(size_t(layer.GetMaxNodesAlloced()), 0);
	f.nodes.clear();
	f.open.clear();
	f.seen.assign((size_t(blocksX) * size_t(blocksZ) + 63) / 64, 0);

	const int e = Entry(f, goal->GetIndex());
	f.nodes[size_t(e)].g = 0.0f;
	f.nodes[size_t(e)].at = float2{first.goal.x, first.goal.z};
	f.open.emplace(int(goal->GetIndex()), Guess(f, f.nodes[size_t(e)].at));
	++counts.fields;
	return int(fields.size()) - 1;
}

// From the goal outwards, cheapest first, until every leaf asked for is reached or
// this frame's share is used up. The costs are those of PathSearch::IterateNodeNeighbors
// (a leaf's average cost times the way across it between the middles of its edges).
void GroupPaths::Grow(Field& f) {
	const NodeLayer& layer = layers->GetLayer(f.layer);
	int left = f.share;
	while (f.wanted > 0 && left > 0) {
		if (f.open.empty()) { f.exhausted = true; return; }
		const SearchQueueNode top = f.open.top();
		f.open.pop();
		const int e = int(f.index[size_t(top.nodeIndex)]) - 1;
		Node cur = f.nodes[size_t(e)];
		// (an entry from before it was reached more cheaply)
		if (top.heapPriority > cur.g + Guess(f, cur.at)) continue;
		--left;
		++f.expansions;
		const INode* node = layer.GetPoolNode(cur.node);
		if (!cur.done) {
			Look(f, *node);
			f.nodes[size_t(e)].done = true;
			if (cur.wanted) --f.wanted;
		}
		f.digest = Mix(f.digest, (std::uint64_t(cur.node) << 32) | HashBits(cur.g));
		const float cost = node->GetMoveCost();
		for (const INode::NeighbourPoints& next : node->GetNeighbours()) {
			if (cur.prev >= 0 && f.nodes[size_t(cur.prev)].node == std::uint32_t(next.nodeId)) continue;
			const float2& at = next.netpoints[0];
			const float g = cur.g + cost * Dist(cur.at, at);
			const int n = Entry(f, std::uint32_t(next.nodeId));
			Node& to = f.nodes[size_t(n)];
			if (g >= to.g) continue;
			to.g = g;
			to.prev = e;
			to.at = at;
			f.open.emplace(next.nodeId, g + Guess(f, at));
		}
	}
	if (f.wanted > 0 && f.expansions >= EXPANSIONS_PER_FIELD) f.exhausted = true;
}

void GroupPaths::Plan(int frame, std::vector<Request>& requests, WorkerPool* workers) {
	for (size_t i = 0; i < fields.size();) {
		if (frame - fields[i].lastUsed <= KEEP_FRAMES) { ++i; continue; }
		++counts.dropped;
		spare.push_back(std::move(fields[i]));
		fields.erase(fields.begin() + std::ptrdiff_t(i));
	}
	if (requests.empty()) return;

	Group(requests);
	for (const Request& r : requests) {
		const int at = Find(r.layer, r.goal);
		if (at >= 0) { fields[size_t(at)].lastUsed = frame; ++counts.reused; }
	}
	// (making one may drop another, never one used on this frame)
	for (size_t n = 0; n < groups.size(); ++n) Make(frame, requests, int(n));
	for (Field& f : fields) f.wanted = 0;
	for (Request& r : requests) {
		r.answer = Answer::Own;
		r.field = Find(r.layer, r.goal);
		if (r.field < 0) continue;
		const NodeLayer& layer = layers->GetLayer(r.layer);
		const INode* from = layer.GetNode(std::uint32_t(SquareOf(r.source.x)), std::uint32_t(SquareOf(r.source.z)));
		const INode* to = layer.GetNode(std::uint32_t(SquareOf(r.goal.x)), std::uint32_t(SquareOf(r.goal.z)));
		if (!Usable(*from) || !Usable(*to)) { r.field = -1; continue; }
		Field& f = fields[size_t(r.field)];
		const int e = Entry(f, from->GetIndex());
		Node& n = f.nodes[size_t(e)];
		if (n.done) { r.answer = Answer::Route; continue; }
		if (f.exhausted) continue;
		r.answer = Answer::Wait;
		if (!n.wanted) { n.wanted = true; ++f.wanted; }
	}

	grow.clear();
	for (size_t i = 0; i < fields.size(); ++i) if (fields[i].wanted > 0) grow.push_back(int(i));
	if (!grow.empty()) {
		for (int i : grow) fields[size_t(i)].share = EXPANSIONS_PER_FRAME / int(grow.size());
		std::uint64_t before = 0, after = 0;
		for (int i : grow) before += std::uint64_t(fields[size_t(i)].expansions);
		const auto work = [this](int, size_t begin, size_t end) { for (size_t i = begin; i < end; ++i) Grow(fields[size_t(grow[i])]); };
		if (workers == nullptr) work(0, 0, grow.size()); else workers->Run(grow.size(), 1, 2, work);
		for (int i : grow) after += std::uint64_t(fields[size_t(i)].expansions);
		counts.expansions += after - before;
		counts.peakExpansions = std::max(counts.peakExpansions, after - before);
	}

	size_t routes = 0, searches = 0;
	for (Request& r : requests) {
		if (r.field < 0) { ++counts.own; continue; }
		Field& f = fields[size_t(r.field)];
		const NodeLayer& layer = layers->GetLayer(r.layer);
		const INode* from = layer.GetNode(std::uint32_t(SquareOf(r.source.x)), std::uint32_t(SquareOf(r.source.z)));
		Node& n = f.nodes[size_t(Entry(f, from->GetIndex()))];
		n.wanted = false;
		if (n.done) r.answer = Answer::Route;
		else if (f.exhausted) r.answer = Answer::Own;
		if (r.answer == Answer::Route && ++routes > ROUTES_PER_FRAME) r.answer = Answer::Wait;
		if (r.answer == Answer::Own && ++searches > SEARCHES_PER_FRAME) r.answer = Answer::Wait;
		if (r.answer == Answer::Own) ++counts.own;
		else if (r.answer == Answer::Wait) ++counts.waits;
		else ++counts.routes;
	}
}

bool GroupPaths::Walk(const Request& r, Scratch& s) const {
	const Field& f = fields[size_t(r.field)];
	const NodeLayer& layer = layers->GetLayer(r.layer);
	const INode* from = layer.GetNode(std::uint32_t(SquareOf(r.source.x)), std::uint32_t(SquareOf(r.source.z)));
	const INode* to = layer.GetNode(std::uint32_t(SquareOf(r.goal.x)), std::uint32_t(SquareOf(r.goal.z)));
	s.route.clear();
	if (from->GetIndex() >= f.index.size() || f.index[from->GetIndex()] == 0) return false;
	const std::uint32_t goal = to->GetIndex();
	s.route.push_back({from->GetIndex(), float2{r.source.x, r.source.z}});
	if (from->GetIndex() == goal) return true;

	// The field's route; a leaf's `at` is where the next one is entered. Out of the first
	// leaf by the neighbour that is best from where the unit is.
	const auto node = [&f](std::uint32_t n) -> const Node& { return f.nodes[size_t(f.index[n]) - 1]; };
	const Node& first = node(from->GetIndex());
	int e = first.prev;
	float2 enter = first.at;
	{
		float best = INF_COST;
		const float cost = from->GetMoveCost();
		for (const INode::NeighbourPoints& next : from->GetNeighbours()) {
			const std::uint32_t n = std::uint32_t(next.nodeId);
			if (n >= f.index.size() || f.index[n] == 0) continue;
			const Node& by = node(n);
			// (one that is nearer the goal: its route does not come back through here)
			if (!by.done || by.g >= first.g) continue;
			const float2& at = next.netpoints[0];
			const float g = cost * Dist(s.route[0].enter, at) + layer.GetPoolNode(n)->GetMoveCost() * Dist(at, by.at) + by.g;
			if (g < best) { best = g; e = int(f.index[n]) - 1; enter = at; }
		}
	}
	bool arrived = false;
	for (; e >= 0; e = f.nodes[size_t(e)].prev) {
		if (s.route.size() >= LONGEST_ROUTE) return false;
		s.route.push_back({f.nodes[size_t(e)].node, enter});
		if (f.nodes[size_t(e)].node == goal) { arrived = true; break; }
		enter = f.nodes[size_t(e)].at;
	}

	// A straight end: from as far back as the goal is seen (a goal beside the field's
	// own is usually in sight of the route). `cost` of a step: to the field's goal.
	const auto toGoal = [&](size_t i) { return (i == 0) ? first.g : node(s.route[i].node).g + layer.GetPoolNode(s.route[i].node)->GetMoveCost() * Dist(s.route[i].enter, node(s.route[i].node).at); };
	if (!arrived && s.route.size() > 1) {
		const float aside = std::max(std::abs(float(f.goalX * SQUARE_SIZE) - r.goal.x), std::abs(float(f.goalZ * SQUARE_SIZE) - r.goal.z));
		const float within = 2.0f * aside * layer.GetPoolNode(goal)->GetMoveCost() + 64.0f;
		size_t low = s.route.size() - 1;
		while (low > 1 && toGoal(low - 1) <= within) --low;
		const size_t span = s.route.size() - 1 - low;
		size_t last = size_t(-1);
		for (int k = 0; k < LINES && !arrived; ++k) {
			const size_t i = low + span * size_t(k) / size_t(LINES - 1);
			if (i == last) continue;
			last = i;
			++s.lines;
			float cost;
			if (!Line(layer, Vec3(s.route[i].enter.x, 0.0f, s.route[i].enter.y), r.goal, layer.GetPoolNode(s.route[i].node), &s.line, cost)) continue;
			s.route.resize(i + 1);
			s.route.insert(s.route.end(), s.line.begin() + 1, s.line.end());
			arrived = true;
		}
	}
	if (!arrived && !Tail(r, f, layer, goal, s)) return false;

	// A straight beginning: to the farthest of a few leaves ahead that is in sight, if
	// going straight costs no more.
	size_t last = 0;
	for (int k = 0; k < LINES; ++k) {
		const size_t i = std::min(size_t(96) >> k, s.route.size() - 1);
		if (i < 2) break;
		if (i == last) continue;
		last = i;
		++s.lines;
		const Vec3 at(s.route[i].enter.x, 0.0f, s.route[i].enter.y);
		float straight;
		if (!Line(layer, Vec3(s.route[0].enter.x, 0.0f, s.route[0].enter.y), at, from, &s.line, straight)) continue;
		float along = 0.0f;
		for (size_t n = 0; n < i; ++n) along += layer.GetPoolNode(s.route[n].node)->GetMoveCost() * Dist(s.route[n].enter, s.route[n + 1].enter);
		if (straight > along) continue;
		const std::uint32_t end = s.line.back().node;
		// (a point on an edge is looked up in one of its two leaves)
		if (end != s.route[i].node && end != s.route[i - 1].node) continue;
		s.next.assign(s.line.begin(), s.line.end());
		s.next.insert(s.next.end(), s.route.begin() + std::ptrdiff_t(end == s.route[i].node ? i + 1 : i), s.route.end());
		s.route.swap(s.next);
		break;
	}

	// No leaf twice (the search's nodes are linked by leaf): the way between the two
	// times is left out, a leaf is crossed straight.
	size_t count = 0;
	for (size_t n = 0; n < s.route.size(); ++n) {
		const Scratch::Step step = s.route[n];
		if (step.node >= s.onRoute.size()) s.onRoute.resize(size_t(step.node) + 1, 0);
		if (const std::uint32_t seen = s.onRoute[step.node]; seen != 0) {
			while (count > seen) s.onRoute[s.route[--count].node] = 0;
			continue;
		}
		s.route[count++] = step;
		s.onRoute[step.node] = std::uint32_t(count);
	}
	s.route.resize(count);
	for (const Scratch::Step& step : s.route) s.onRoute[step.node] = 0;
	return true;
}

bool GroupPaths::Tail(const Request& r, const Field& f, const NodeLayer& layer, std::uint32_t goal, Scratch& s) const {
	++s.tails;
	// The goal is another leaf: back from it, cheapest first, to where leaving the route
	// costs least. Leaving at a leaf saves what the field's route goes on from there.
	for (size_t i = 0; i < s.route.size(); ++i) {
		const std::uint32_t n = s.route[i].node;
		if (n >= s.onRoute.size()) s.onRoute.resize(size_t(n) + 1, 0);
		s.onRoute[n] = std::uint32_t(i) + 1;
	}
	s.tail.clear();
	s.open.clear();
	const auto entry = [&s](std::uint32_t n) {
		if (n >= s.index.size()) s.index.resize(size_t(n) + 1, 0);
		if (s.index[n] == 0) {
			s.tail.push_back({n, -1, INF_COST, float2{0.0f, 0.0f}, false});
			s.index[n] = std::uint32_t(s.tail.size());
		}
		return int(s.index[n]) - 1;
	};
	const int first = entry(goal);
	s.tail[size_t(first)].g = 0.0f;
	s.tail[size_t(first)].at = float2{r.goal.x, r.goal.z};
	s.open.emplace(int(goal), 0.0f);
	float best = INF_COST;
	int bestTail = -1, bestRoute = -1;
	int left = TAIL_EXPANSIONS;
	while (!s.open.empty() && left > 0) {
		const SearchQueueNode top = s.open.top();
		s.open.pop();
		const int t = int(s.index[size_t(top.nodeIndex)]) - 1;
		const Scratch::Tail cur = s.tail[size_t(t)];
		if (cur.done || top.heapPriority > cur.g) continue;
		s.tail[size_t(t)].done = true;
		--left;
		const std::uint32_t on = (cur.node < s.onRoute.size()) ? s.onRoute[cur.node] : 0;
		if (on != 0) {
			const float value = cur.g - f.nodes[size_t(f.index[cur.node]) - 1].g;
			if (value < best) { best = value; bestTail = t; bestRoute = int(on) - 1; }
			// once met, look on only a little further: as far again as it took
			left = std::min(left, TAIL_EXPANSIONS - left);
			continue;
		}
		const INode* node = layer.GetPoolNode(cur.node);
		const float cost = node->GetMoveCost();
		for (const INode::NeighbourPoints& next : node->GetNeighbours()) {
			const float2& at = next.netpoints[0];
			const float g = cur.g + cost * Dist(cur.at, at);
			const int n = entry(std::uint32_t(next.nodeId));
			Scratch::Tail& into = s.tail[size_t(n)];
			if (g >= into.g) continue;
			into.g = g;
			into.prev = t;
			into.at = at;
			s.open.emplace(next.nodeId, g);
		}
	}
	for (const Scratch::Step& step : s.route) s.onRoute[step.node] = 0;
	if (bestTail >= 0) {
		s.route.resize(size_t(bestRoute) + 1);
		for (int t = bestTail; s.tail[size_t(t)].prev >= 0; t = s.tail[size_t(t)].prev) {
			s.route.push_back({s.tail[size_t(s.tail[size_t(t)].prev)].node, s.tail[size_t(t)].at});
		}
	}
	for (const Scratch::Tail& t : s.tail) s.index[t.node] = 0;
	return bestTail >= 0;
}

bool GroupPaths::Line(const NodeLayer& layer, const Vec3& a, const Vec3& b, const INode* start, std::vector<Scratch::Step>* leaves, float& cost) {
	// in squares
	const float ax = a.x / float(SQUARE_SIZE), az = a.z / float(SQUARE_SIZE);
	const float dx = b.x / float(SQUARE_SIZE) - ax, dz = b.z / float(SQUARE_SIZE) - az;
	const float length = Sqrt(dx * dx + dz * dz) * float(SQUARE_SIZE);
	const int mapx = layer.GetMapX(), mapz = layer.GetMapZ();
	int x = std::clamp(ToInt(ax), 0, mapx - 1), z = std::clamp(ToInt(az), 0, mapz - 1);
	if (start != nullptr) { x = std::clamp(x, start->xmin(), start->xmax() - 1); z = std::clamp(z, start->zmin(), start->zmax() - 1); }
	const int ex = std::clamp(ToInt(b.x / float(SQUARE_SIZE)), 0, mapx - 1), ez = std::clamp(ToInt(b.z / float(SQUARE_SIZE)), 0, mapz - 1);
	float before = 0.0f;
	float2 enter{a.x, a.z};
	cost = 0.0f;
	if (leaves != nullptr) leaves->clear();
	for (int steps = 0; steps < 4 * (mapx + mapz); ++steps) {
		const INode* leaf = layer.GetNode(std::uint32_t(x), std::uint32_t(z));
		if (!Usable(*leaf)) return false;
		if (leaves != nullptr) leaves->push_back({leaf->GetIndex(), enter});
		if (ex >= leaf->xmin() && ex < leaf->xmax() && ez >= leaf->zmin() && ez < leaf->zmax()) {
			cost += leaf->GetMoveCost() * (1.0f - before) * length;
			return true;
		}
		// where the line leaves it
		const float tx = (dx > 0.0f) ? (float(leaf->xmax()) - ax) / dx : ((dx < 0.0f) ? (float(leaf->xmin()) - ax) / dx : INF_COST);
		const float tz = (dz > 0.0f) ? (float(leaf->zmax()) - az) / dz : ((dz < 0.0f) ? (float(leaf->zmin()) - az) / dz : INF_COST);
		const float t = std::min(tx, tz);
		if (!(t <= 1.0f)) return false;
		if (tx <= tz) {
			x = (dx > 0.0f) ? leaf->xmax() : leaf->xmin() - 1;
			const float at = az + dz * tx;
			z = std::clamp(ToInt(at), leaf->zmin(), leaf->zmax() - 1);
			enter = float2{float((dx > 0.0f) ? leaf->xmax() : leaf->xmin()) * SQUARE_SIZE, std::clamp(at, float(leaf->zmin()), float(leaf->zmax())) * SQUARE_SIZE};
		} else {
			z = (dz > 0.0f) ? leaf->zmax() : leaf->zmin() - 1;
			const float at = ax + dx * tz;
			x = std::clamp(ToInt(at), leaf->xmin(), leaf->xmax() - 1);
			enter = float2{std::clamp(at, float(leaf->xmin()), float(leaf->xmax())) * SQUARE_SIZE, float((dz > 0.0f) ? leaf->zmax() : leaf->zmin()) * SQUARE_SIZE};
		}
		if (x < 0 || z < 0 || x >= mapx || z >= mapz) return false;
		cost += leaf->GetMoveCost() * std::max(0.0f, t - before) * length;
		before = std::max(before, t);
	}
	return false;
}

void GroupPaths::PlanStraight(const std::vector<Request>& requests, std::vector<std::uint8_t>& answer) {
	answer.assign(requests.size(), 0);
	if (requests.empty()) return;
	Group(requests);
	for (size_t i = 0; i < requests.size(); ++i) {
		const Request& r = requests[i];
		if (groupOf[i] < 0 && Find(r.layer, r.goal) < 0) continue;
		const NodeLayer& layer = layers->GetLayer(r.layer);
		// (a goal that is not open: how near the line gets decides, so every square is asked)
		answer[i] = Usable(*layer.GetNode(std::uint32_t(SquareOf(r.source.x)), std::uint32_t(SquareOf(r.source.z))))
			&& Usable(*layer.GetNode(std::uint32_t(SquareOf(r.goal.x)), std::uint32_t(SquareOf(r.goal.z))));
	}
}

std::uint64_t GroupPaths::Digest() const {
	std::uint64_t h = Mix(made, fields.size());
	for (const Field& f : fields) {
		h = Mix(h, f.digest);
		h = Mix(h, (std::uint64_t(std::uint32_t(f.lastUsed)) << 32) | std::uint32_t(f.expansions));
		h = Mix(h, (std::uint64_t(f.exhausted) << 32) | std::uint32_t(f.open.size()));
	}
	return h;
}

}  // namespace qtpfs
}  // namespace barsim
