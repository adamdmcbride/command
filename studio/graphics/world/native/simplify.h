// A mesh with fewer triangles, for far away.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace command {
// index: corners of triangles; at: three numbers a point; looks: `each` more (normal, colour ...), mattering as much as weigh says;
// part: which part each point belongs to. want: the share of triangles to keep; most_wrong: how far off the shape may be, as a share of
// its size.
std::vector<int> simplify(const std::vector<int> &index, const std::vector<float> &at, const std::vector<float> &looks, const float *weigh, int each, const std::vector<int> &part, float want, float most_wrong);

// Points that are the same in all their `each` numbers become one. Returns how many are left.
size_t weld(std::vector<float> &points, size_t each, std::vector<unsigned int> &index);

// A mesh at every degree of detail at once: clusters of triangles in groups. A group's clusters were joined and thinned to make the
// coarser ones that know it as `finer`. Draw a cluster if its group is off by more than can be seen, and the one it was made from (if
// any) is not: the pieces always meet.
static const int CLUSTER = 128; // the most triangles in one
struct Clusters {
	struct Group {
		float middle[3], radius, off;
	};
	struct Cluster {
		int group, finer, triangles;
	};
	std::vector<Group> groups;
	std::vector<Cluster> clusters;
	std::vector<unsigned int> corners; // CLUSTER * 3 a cluster
};
// points: place, normal, place on a picture, colour, then what is left of `each`.
Clusters clusters(const std::vector<float> &points, size_t each, const std::vector<unsigned int> &index);
// Corners of the finest whole one with no more than `most` triangles (or the coarsest there is), as far inside as it is off: what is
// drawn is never in its shadow.
std::vector<float> stand_in(const Clusters &made, const std::vector<float> &points, size_t each, size_t most);
// Points of `each` bytes (a multiple of 4), made small for a file, and back: false when they are not that.
std::vector<uint8_t> squeeze(const void *points, size_t many, size_t each);
bool unsqueeze(const std::vector<uint8_t> &from, void *points, size_t many, size_t each);
} // namespace command
