// meshoptimizer, under names of its own: the engine has one inside it too, and the two must not be mixed up.
#define meshopt command_meshopt
#define meshopt_Allocator command_meshopt_Allocator
#define meshopt_buildMeshlets command_meshopt_buildMeshlets
#define meshopt_buildMeshletsBound command_meshopt_buildMeshletsBound
#define meshopt_buildMeshletsFlex command_meshopt_buildMeshletsFlex
#define meshopt_buildMeshletsScan command_meshopt_buildMeshletsScan
#define meshopt_buildMeshletsSpatial command_meshopt_buildMeshletsSpatial
#define meshopt_computeClusterBounds command_meshopt_computeClusterBounds
#define meshopt_computeMeshletBounds command_meshopt_computeMeshletBounds
#define meshopt_computeSphereBounds command_meshopt_computeSphereBounds
#define meshopt_extractMeshletIndices command_meshopt_extractMeshletIndices
#define meshopt_filterIndexBuffer command_meshopt_filterIndexBuffer
#define meshopt_filterIndexBufferMulti command_meshopt_filterIndexBufferMulti
#define meshopt_generateAdjacencyIndexBuffer command_meshopt_generateAdjacencyIndexBuffer
#define meshopt_generatePositionRemap command_meshopt_generatePositionRemap
#define meshopt_generateProvokingIndexBuffer command_meshopt_generateProvokingIndexBuffer
#define meshopt_generateShadowIndexBuffer command_meshopt_generateShadowIndexBuffer
#define meshopt_generateShadowIndexBufferMulti command_meshopt_generateShadowIndexBufferMulti
#define meshopt_generateTessellationIndexBuffer command_meshopt_generateTessellationIndexBuffer
#define meshopt_generateVertexRemap command_meshopt_generateVertexRemap
#define meshopt_generateVertexRemapCustom command_meshopt_generateVertexRemapCustom
#define meshopt_generateVertexRemapMulti command_meshopt_generateVertexRemapMulti
#define meshopt_optimizeMeshlet command_meshopt_optimizeMeshlet
#define meshopt_optimizeMeshletLevel command_meshopt_optimizeMeshletLevel
#define meshopt_partitionClusters command_meshopt_partitionClusters
#define meshopt_remapIndexBuffer command_meshopt_remapIndexBuffer
#define meshopt_remapVertexBuffer command_meshopt_remapVertexBuffer
#define meshopt_setAllocator command_meshopt_setAllocator
#define meshopt_setAllocatorCache command_meshopt_setAllocatorCache
#define meshopt_simplify command_meshopt_simplify
#define meshopt_simplifyEdge command_meshopt_simplifyEdge
#define meshopt_simplifyPoints command_meshopt_simplifyPoints
#define meshopt_simplifyPrune command_meshopt_simplifyPrune
#define meshopt_simplifyScale command_meshopt_simplifyScale
#define meshopt_simplifySloppy command_meshopt_simplifySloppy
#define meshopt_simplifyWithAttributes command_meshopt_simplifyWithAttributes
#define meshopt_simplifyWithUpdate command_meshopt_simplifyWithUpdate
#define meshopt_spatialClusterPoints command_meshopt_spatialClusterPoints
#define meshopt_spatialSortRemap command_meshopt_spatialSortRemap
#define meshopt_spatialSortTriangles command_meshopt_spatialSortTriangles
#define meshopt_decodeVertexBuffer command_meshopt_decodeVertexBuffer
#define meshopt_decodeVertexVersion command_meshopt_decodeVertexVersion
#define meshopt_encodeVertexBuffer command_meshopt_encodeVertexBuffer
#define meshopt_encodeVertexBufferBound command_meshopt_encodeVertexBufferBound
#define meshopt_encodeVertexBufferLevel command_meshopt_encodeVertexBufferLevel
#define meshopt_encodeVertexVersion command_meshopt_encodeVertexVersion

#include "meshoptimizer/allocator.cpp"
#include "meshoptimizer/clusterizer.cpp"
#include "meshoptimizer/indexgenerator.cpp"
#include "meshoptimizer/meshletutils.cpp"
#include "meshoptimizer/partition.cpp"
#include "meshoptimizer/simplifier.cpp"
#include "meshoptimizer/spatialorder.cpp"
#include "meshoptimizer/vertexcodec.cpp"
#define CLUSTERLOD_IMPLEMENTATION
#include "meshoptimizer/clusterlod.h"

#include "simplify.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace {
// How much of itself a shape shows to each of 13 ways of looking (its front faces only), and the box about it.
struct Shown {
	float area[26] = {}, low[3] = { 1e30f, 1e30f, 1e30f }, high[3] = { -1e30f, -1e30f, -1e30f };
};
using Parts = std::unordered_map<int, Shown>;

Parts shown(const std::vector<int> &index, const std::vector<float> &at, const std::vector<float> &looks, int each, const std::vector<int> &part) {
	Parts all;
	for (size_t i = 0; i + 2 < index.size(); i += 3) {
		Shown &s = all[part[index[i]]];
		float e[2][3], n[3], facing = 0.0f;
		const float *a = &at[size_t(index[i]) * 3];
		for (int k = 0; k < 3; k++) {
			e[0][k] = at[size_t(index[i + 1]) * 3 + k] - a[k];
			e[1][k] = at[size_t(index[i + 2]) * 3 + k] - a[k];
		}
		for (int k = 0; k < 3; k++) { // clockwise, as Godot's faces are
			n[k] = e[1][(k + 1) % 3] * e[0][(k + 2) % 3] - e[1][(k + 2) % 3] * e[0][(k + 1) % 3];
			for (int c = 0; c < 3; c++) {
				facing += n[k] * looks[size_t(index[i + c]) * each + k];
				float x = at[size_t(index[i + c]) * 3 + k];
				s.low[k] = std::min(s.low[k], x);
				s.high[k] = std::max(s.high[k], x);
			}
		}
		if (facing < 0.0f) {
			continue; // turned inside out, so it is not drawn
		}
		int way = 0;
		for (int z = -1; z <= 1; z++) {
			for (int y = -1; y <= 1; y++) {
				for (int x = -1; x <= 1; x++) {
					if (x || y || z) {
						s.area[way++] += std::max(0.0f, (n[0] * x + n[1] * y + n[2] * z) / std::sqrt(float(x * x + y * y + z * z)));
					}
				}
			}
		}
	}
	return all;
}

// Whether the simpler shape still shows everything: no part gone, shrunk or thinned out.
// loss: how much may go, as a share of the whole model's size.
bool good(const Parts &was, const Parts &is, float across, float loss) {
	for (const auto &p : was) {
		auto found = is.find(p.first);
		float size = 0.0f;
		for (int k = 0; k < 3; k++) {
			size += (p.second.high[k] - p.second.low[k]) * (p.second.high[k] - p.second.low[k]);
		}
		if (std::sqrt(size) < across * loss) {
			continue; // a pixel or two at most
		}
		if (found == is.end()) {
			return false;
		}
		for (int k = 0; k < 3; k++) {
			if (std::fabs(found->second.low[k] - p.second.low[k]) > across * loss || std::fabs(found->second.high[k] - p.second.high[k]) > across * loss) {
				return false;
			}
		}
		for (int w = 0; w < 26; w++) {
			if (found->second.area[w] < p.second.area[w] * (0.75f - 3.0f * loss)) {
				return false;
			}
		}
	}
	return true;
}
} // namespace

static std::vector<int> fewer(const std::vector<int> &index, const std::vector<float> &at, const std::vector<float> &looks, const float *weigh, int each, const std::vector<int> &part, float want, float most_wrong) {
	if (index.size() <= 12) {
		return index;
	}
	std::vector<unsigned int> from(index.begin(), index.end()), to(index.size());
	size_t points = at.size() / 3, target = std::max<size_t>(12, size_t(float(index.size()) * want) / 3 * 3);
	float size = meshopt_simplifyScale(at.data(), points, 12);
	size_t n = meshopt_simplifyWithAttributes(to.data(), from.data(), from.size(), at.data(), points, 12, looks.data(), size_t(each) * 4, weigh, size_t(each), nullptr, target, most_wrong * size,
			meshopt_SimplifyPrune | meshopt_SimplifyPermissive | meshopt_SimplifySparse | meshopt_SimplifyErrorAbsolute, nullptr);
	to.resize(n);
	if (n > target * 5 / 4) { // many small shapes: pull each part's points together by place alone, never one part's into another's
		std::unordered_map<int, std::vector<unsigned int>> parts;
		std::vector<int> order;
		for (size_t i = 0; i + 2 < to.size(); i += 3) {
			auto &p = parts[part[to[i]]];
			if (p.empty()) {
				order.push_back(part[to[i]]);
			}
			p.insert(p.end(), to.begin() + i, to.begin() + i + 3);
		}
		std::vector<unsigned int> all;
		for (int key : order) {
			auto &p = parts[key];
			std::vector<unsigned int> less(p.size());
			size_t share = std::min(p.size(), std::max<size_t>(12, size_t(float(p.size()) * float(target) / float(n)) / 3 * 3));
			size_t m = meshopt_simplifySloppy(less.data(), p.data(), p.size(), at.data(), points, 12, nullptr, share, 0.25f, nullptr);
			all.insert(all.end(), m ? less.begin() : p.begin(), m ? less.begin() + m : p.end());
		}
		to = all;
	}
	return std::vector<int>(to.begin(), to.end());
}

size_t command::weld(std::vector<float> &points, size_t each, std::vector<unsigned int> &index) {
	const size_t many = points.size() / each;
	std::vector<unsigned int> to(many);
	const size_t left = meshopt_generateVertexRemap(to.data(), nullptr, many, points.data(), many, each * 4);
	std::vector<float> kept(left * each);
	for (size_t i = 0; i < many; i++) {
		std::copy_n(&points[i * each], each, &kept[to[i] * each]);
	}
	for (auto &i : index) {
		i = to[i];
	}
	points = std::move(kept);
	return left;
}

command::Clusters command::clusters(const std::vector<float> &points, size_t each, const std::vector<unsigned int> &index) {
	Clusters out;
	clodConfig config = clodDefaultConfig(CLUSTER);
	const float weights[] = { 0.5f, 0.5f, 0.5f, 0.25f, 0.25f, 0.5f, 0.5f, 0.5f }; // normal, place on a picture, colour
	clodMesh mesh = {};
	mesh.indices = index.data();
	mesh.index_count = index.size();
	mesh.vertex_count = points.size() / each;
	mesh.vertex_positions = points.data();
	mesh.vertex_positions_stride = each * 4;
	mesh.vertex_attributes = points.data() + 3;
	mesh.vertex_attributes_stride = each * 4;
	mesh.attribute_weights = weights;
	mesh.attribute_count = 8;
	mesh.attribute_protect_mask = 3 << 3; // pictures do not tear
	clodBuild(config, mesh, [&out](clodGroup group, const clodCluster *some, size_t many) -> int {
		const auto &b = group.simplified;
		out.groups.push_back({ { b.center[0], b.center[1], b.center[2] }, b.radius, b.error });
		for (size_t i = 0; i < many; i++) {
			const size_t start = out.corners.size();
			out.corners.insert(out.corners.end(), some[i].indices, some[i].indices + some[i].index_count);
			out.corners.resize(start + CLUSTER * 3, some[i].indices[0]); // the rest have no size
			out.clusters.push_back({ int(out.groups.size()) - 1, some[i].refined, int(some[i].index_count / 3) });
		}
		return int(out.groups.size()) - 1;
	});
	return out;
}

// As few triangles as asked for, or as many more as it takes for nothing to go missing; each part on its own, where none share a triangle.
std::vector<int> command::simplify(const std::vector<int> &index, const std::vector<float> &at, const std::vector<float> &looks, const float *weigh, int each, const std::vector<int> &part, float want, float most_wrong) {
	const Parts all = shown(index, at, looks, each, part);
	float low[3] = { 1e30f, 1e30f, 1e30f }, high[3] = { -1e30f, -1e30f, -1e30f }, across = 0.0f;
	for (const auto &p : all) {
		for (int k = 0; k < 3; k++) {
			low[k] = std::min(low[k], p.second.low[k]);
			high[k] = std::max(high[k], p.second.high[k]);
		}
	}
	for (int k = 0; k < 3; k++) {
		across += (high[k] - low[k]) * (high[k] - low[k]);
	}
	across = std::sqrt(across);
	std::unordered_map<int, size_t> place;
	std::vector<std::vector<int>> groups;
	bool apart = true;
	for (size_t i = 0; i + 2 < index.size(); i += 3) {
		const int key = part[index[i]];
		apart = apart && part[index[i + 1]] == key && part[index[i + 2]] == key;
		auto found = place.emplace(key, groups.size());
		if (found.second) {
			groups.emplace_back();
		}
		auto &g = groups[found.first->second];
		g.insert(g.end(), index.begin() + i, index.begin() + i + 3);
	}
	if (!apart) {
		groups.assign(1, index);
	}
	std::vector<int> out;
	for (const std::vector<int> &group : groups) {
		const Parts was = shown(group, at, looks, each, part);
		std::vector<int> best = group;
		float wrong = most_wrong;
		for (float share = want; share < 0.9f; share *= 1.5f, wrong *= 0.7f) {
			std::vector<int> is = fewer(group, at, looks, weigh, each, part, share, wrong);
			if (is.size() < best.size() && good(was, shown(is, at, looks, each, part), across, std::max(0.03f, most_wrong))) {
				best = is;
				break;
			}
		}
		out.insert(out.end(), best.begin(), best.end());
	}
	return out;
}

std::vector<float> command::stand_in(const Clusters &made, const std::vector<float> &points, size_t each, size_t most) {
	std::vector<float> steps;
	for (const auto &g : made.groups) {
		steps.push_back(g.off);
	}
	std::sort(steps.begin(), steps.end());
	const auto drawn = [&made](float off, const Clusters::Cluster &c) { return made.groups[c.group].off > off && (c.finer < 0 || made.groups[c.finer].off <= off); };
	size_t low = 0, high = steps.size(); // the finest that is few enough
	while (low < high) {
		const size_t at = (low + high) / 2;
		size_t many = 0;
		for (const auto &c : made.clusters) {
			many += drawn(at ? steps[at - 1] : 0.0f, c) ? c.triangles : 0;
		}
		many <= most ? high = at : low = at + 1;
	}
	const float off = low ? std::min(steps[std::min(low, steps.size()) - 1], 1e30f) : 0.0f;
	std::vector<float> out;
	for (size_t i = 0; i < made.clusters.size(); i++) {
		if (!drawn(off, made.clusters[i])) {
			continue;
		}
		for (int j = 0; j < made.clusters[i].triangles * 3; j++) {
			const float *p = &points[made.corners[i * CLUSTER * 3 + j] * each];
			for (int k = 0; k < 3; k++) {
				out.push_back(p[k] - p[3 + k] * off);
			}
		}
	}
	return out;
}

std::vector<uint8_t> command::squeeze(const void *points, size_t many, size_t each) {
	std::vector<uint8_t> out(meshopt_encodeVertexBufferBound(many, each));
	out.resize(meshopt_encodeVertexBuffer(out.data(), out.size(), points, many, each));
	return out;
}
bool command::unsqueeze(const std::vector<uint8_t> &from, void *points, size_t many, size_t each) {
	return meshopt_decodeVertexBuffer(points, many, each, from.data(), from.size()) == 0;
}
