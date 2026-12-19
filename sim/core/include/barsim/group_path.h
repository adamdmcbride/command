// BAR native simulation core (GPL v2 or later). Not Recoil's: an option of the native
// simulation, off by default (Sim::SetGroupPaths). Off, nothing here runs and every
// result is the port's (qtpfs_manager.h).
//
// Paths for groups. Units of one move class that ask for a path to the same part of
// the map share one search: a cost field, made once, from the goal outwards over the
// leaves of that class's quad tree (the tree is the sector hierarchy: a leaf is an
// open sector of any size). Every leaf the field has reached knows the next leaf
// towards the goal, so a unit's route is a walk along it: no search of its own. The
// route becomes an ordinary QTPFS path (nodes, points, smoothing), so everything that
// follows paths, repairs them and marks them dirty stays as it is, and so does
// steering. A unit whose goal is another leaf near the field's goal (a formation)
// leaves the field's route where a short search back from its own goal meets it.
//
// Everything else keeps its own search, as with the option off: fewer than MIN_GROUP
// units, the straight line is free (tested first), a goal that is closed or exit-only,
// a start the field cannot reach, a route that has to be repaired because the ground or
// a building changed under it, a unit given another goal.
//
// Work is counted in leaves, never in time: EXPANSIONS_PER_FRAME for all fields
// together, ROUTES_PER_FRAME routes, SEARCHES_PER_FRAME searches for those a field could
// not serve. What is over them waits for the next frame, its
// unit moving as units do while their search is queued; after LONGEST_WAIT it searches
// itself (ground that changes every frame keeps ending the field). A field is looked up by
// class, goal and what the map was like when it was begun: changed ground it had
// looked at ends it (Invalidate). FIELDS are kept; the one unused longest goes first,
// the older one of two.
//
// Deterministic: fields are grown in their order with fixed shares of the work, from
// the node layers alone; routes read finished fields and write their own path. The
// contents of every field are in the state hash (Digest).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "barsim/fmath.h"
#include "barsim/qtpfs_nodes.h"
#include "barsim/qtpfs_search.h"

namespace barsim {

class WorkerPool;

namespace qtpfs {

class GroupPaths {
public:
	static constexpr int REACH = 96;                     // squares from a field's goal to one that may share it
	static constexpr size_t MIN_GROUP = 6;               // requests of one frame that start a field
	static constexpr size_t FIELDS = 24;
	static constexpr int EXPANSIONS_PER_FRAME = 16384;   // leaves, all fields
	static constexpr int EXPANSIONS_PER_FIELD = 131072;  // in all: a field is not grown further
	static constexpr size_t ROUTES_PER_FRAME = 128;
	static constexpr size_t SEARCHES_PER_FRAME = 64;     // of their own, for requests a field could not serve
	static constexpr size_t LONGEST_ROUTE = 1024;        // leaves; a longer way is searched for piece by piece, as ever
	static constexpr int LINES = 6;                      // straight lines tried at each end of a route
	static constexpr int TAIL_EXPANSIONS = 256;          // of the search back from a unit's own goal
	static constexpr int LONGEST_WAIT = 30;              // frames a request waits before it searches itself
	static constexpr int KEEP_FRAMES = 300;              // a field nobody used is dropped

	enum class Answer : std::uint8_t { Own, Wait, Route };
	struct Request {
		int layer = 0;
		Vec3 source, goal;
		Answer answer = Answer::Own;
		int field = -1;
	};
	// One worker's scratch for Walk.
	struct Scratch {
		struct Step { std::uint32_t node; float2 enter; };   // a leaf of the route and where it is entered
		std::vector<Step> route, line, next;
		std::uint64_t tails = 0, lines = 0;                   // counts
		std::vector<std::uint32_t> index;                     // leaf -> tail entry + 1 (kept clean between calls)
		struct Tail { std::uint32_t node; std::int32_t prev; float g; float2 at; bool done; };
		std::vector<Tail> tail;
		SearchPriorityQueue open;
		std::vector<std::uint32_t> onRoute;                   // leaf -> position in route + 1 (likewise)
	};

	void Init(const Map* map, NodeLayers* layers);

	// The quads the layers re-tesselated this frame.
	void Invalidate(const std::vector<NodeLayers::UpdatedRect>& rects);
	// Decides every request's answer, makes and grows fields.
	void Plan(int frame, std::vector<Request>& requests, WorkerPool* workers);
	// The route of a request answered Route: scratch.route, from the leaf of its source
	// to the leaf of its goal. False: it has to search after all. Any thread.
	bool Walk(const Request& r, Scratch& scratch) const;

	// Whether the straight line from a to b crosses open leaves only: the layer's answer
	// to what PathSearch::ExecuteRawSearch asks of every square and its surroundings.
	// (The layer may be some frames behind a new building; then the path is marked dead
	// when it has caught up, like any other.)
	static bool Straight(const NodeLayer& layer, const Vec3& a, const Vec3& b) { float cost; return Line(layer, a, b, nullptr, nullptr, cost); }
	// Those of the raw requests whose straight line is to be looked up so.
	void PlanStraight(const std::vector<Request>& requests, std::vector<std::uint8_t>& answer);

	// Everything here that later frames depend on.
	std::uint64_t Digest() const;

	// Where the work went (not state).
	struct Counts { std::uint64_t fields = 0, reused = 0, expansions = 0, routes = 0, waits = 0, own = 0, dropped = 0, peakExpansions = 0; };
	const Counts& GetCounts() const { return counts; }
	size_t NumFields() const { return fields.size(); }

private:
	struct Node {
		std::uint32_t node;
		std::int32_t prev;          // entry of the next leaf towards the goal, -1: the goal's
		float g;
		float2 at;                  // where the two leaves touch (the goal itself in the first)
		bool done, wanted;
	};
	struct Field {
		std::uint64_t id = 0;       // in order of making
		int layer = 0;
		int goalX = 0, goalZ = 0;               // square of its goal
		int lastUsed = 0;
		bool exhausted = false;
		float hMult = 0.0f;
		float x1 = 0, z1 = 0, x2 = 0, z2 = 0;   // where the first requests came from: what the search heads for
		int expansions = 0, wanted = 0, share = 0;
		std::uint64_t digest = 0;
		std::vector<std::uint32_t> index;       // leaf -> entry + 1
		std::vector<Node> nodes;
		SearchPriorityQueue open;
		std::vector<std::uint64_t> seen;        // blocks of the map the search looked at
	};

	// The same; the leaves it crosses, where, and what that costs. `start`: the leaf a is
	// taken to be in (it may lie on the edge between two).
	static bool Line(const NodeLayer& layer, const Vec3& a, const Vec3& b, const INode* start, std::vector<Scratch::Step>* leaves, float& cost);
	bool Tail(const Request& r, const Field& f, const NodeLayer& layer, std::uint32_t goal, Scratch& s) const;
	int Find(int layer, const Vec3& goal) const;
	// Requests no field serves, put together by class and goal: groups[n] is the number
	// of the request nearest the middle of group n, groupOf[i] a request's group (-1: in
	// none of MIN_GROUP).
	void Group(const std::vector<Request>& requests);
	int Make(int frame, const std::vector<Request>& requests, int group);
	int Entry(Field& f, std::uint32_t node);
	void Grow(Field& f);
	void Look(Field& f, const INode& node);
	float Guess(const Field& f, const float2& p) const;

	const Map* map = nullptr;
	NodeLayers* layers = nullptr;
	int blocksX = 0, blocksZ = 0;
	std::uint64_t made = 0;
	std::vector<Field> fields;
	std::vector<Field> spare;                   // memory of dropped fields
	std::vector<int> groups, groupOf, left, members;   // scratch of Plan
	std::vector<int> grow;
	Counts counts;
};

}  // namespace qtpfs
}  // namespace barsim
