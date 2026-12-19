// Bones that fit a model of a person, and how much each moves which points: Pinocchio (Baran and Popovic, 2007), made to
// compile today: its hash maps are std's, its names are its own, its private parts public. LGPL: see README.txt.
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <fstream>
#include <functional>
#include <iostream>
#include <limits>
#include <list>
#include <map>
#include <numeric>
#include <queue>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
namespace pinocchio {
using namespace std;
using std::sqrt; using std::log; using std::fabs; using std::abs; using std::pow; using std::exp; using std::sin; using std::cos; using std::acos; using std::floor; using std::ceil;
#include "attachment.inc"
#include "discretization.inc"
#include "embedding.inc"
#include "graphutils.inc"
#include "indexer.inc"
#include "intersector.inc"
#include "lsqSolver.inc"
#include "matrix.inc"
#include "mesh.inc"
#include "pinocchioApi.inc"
#include "refinement.inc"
#include "skeleton.inc"
}

// `points` (3 each) and `corners` (3 a triangle, counterclockwise): one closed skin, facing +z. Out: 18 joints (3 each), and 17
// weights a point. False if no person fits it.
extern "C" __attribute__((visibility("hidden"))) bool command_fit(const double *points, size_t count, const unsigned *corners, size_t corner_count, double *joints, float *weights) {
	using namespace pinocchio;
	static ostringstream said;
	said.str("");
	Debugging::setOutStream(said);
	Mesh mesh;
	mesh.vertices.resize(count);
	for (size_t i = 0; i < count; i++) {
		mesh.vertices[i].pos = Vector3(points[i * 3], points[i * 3 + 1], points[i * 3 + 2]);
	}
	mesh.edges.resize(corner_count);
	for (size_t i = 0; i < corner_count; i++) {
		mesh.edges[i].vertex = corners[i];
	}
	mesh.computeTopology();
	if (mesh.vertices.empty() || !mesh.integrityCheck()) {
		return false;
	}
	HumanSkeleton person;
	const PinocchioOutput fit = autorig(person, mesh);
	if (fit.embedding.size() != 18 || !fit.attachment) {
		return false;
	}
	const Mesh placed = prepareMesh(mesh);
	for (int i = 0; i < 18; i++) {
		const Vector3 at = (fit.embedding[i] - placed.toAdd) / placed.scale;
		joints[i * 3] = at[0], joints[i * 3 + 1] = at[1], joints[i * 3 + 2] = at[2];
	}
	for (size_t i = 0; i < count; i++) {
		const Vector<double, -1> of = fit.attachment->getWeights(i);
		for (int k = 0; k < 17; k++) {
			weights[i * 17 + k] = float(of[k]);
		}
	}
	delete fit.attachment;
	return true;
}
