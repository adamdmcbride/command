// meshoptimizer (MIT), the Studio's copy (studio/graphics/world/native/meshoptimizer), under names of its own: Godot
// has one inside it, and the Studio's world library another (command_meshopt_*); none of them may be mixed up.
#define meshopt barsim_meshopt
#define meshopt_Allocator barsim_meshopt_Allocator
#define meshopt_setAllocator barsim_meshopt_setAllocator
#define meshopt_setAllocatorCache barsim_meshopt_setAllocatorCache
#define meshopt_simplify barsim_meshopt_simplify
#define meshopt_simplifyEdge barsim_meshopt_simplifyEdge
#define meshopt_simplifyPoints barsim_meshopt_simplifyPoints
#define meshopt_simplifyPrune barsim_meshopt_simplifyPrune
#define meshopt_simplifyScale barsim_meshopt_simplifyScale
#define meshopt_simplifySloppy barsim_meshopt_simplifySloppy
#define meshopt_simplifyWithAttributes barsim_meshopt_simplifyWithAttributes
#define meshopt_simplifyWithUpdate barsim_meshopt_simplifyWithUpdate
#define meshopt_optimizeVertexCache barsim_meshopt_optimizeVertexCache
#define meshopt_optimizeVertexCacheFifo barsim_meshopt_optimizeVertexCacheFifo
#define meshopt_optimizeVertexCacheStrip barsim_meshopt_optimizeVertexCacheStrip
#define meshopt_optimizeVertexCacheTable barsim_meshopt_optimizeVertexCacheTable

#include "../../studio/graphics/world/native/meshoptimizer/allocator.cpp"
#include "../../studio/graphics/world/native/meshoptimizer/simplifier.cpp"
#include "../../studio/graphics/world/native/meshoptimizer/vcacheoptimizer.cpp"

#include "mesh_levels.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>


namespace godot {

// (Mesh.ArrayType: the class itself is not in our bindings' list)
namespace mesh_array { enum { ARRAY_VERTEX = 0, ARRAY_NORMAL = 1, ARRAY_TEX_UV = 4, ARRAY_TEX_UV2 = 5, ARRAY_INDEX = 12, ARRAY_MAX = 13 }; }

void MeshLevels::_bind_methods() {
	ClassDB::bind_static_method("MeshLevels", D_METHOD("levels", "arrays", "errors", "pieces", "normal", "paint"), &MeshLevels::levels);
}

Dictionary MeshLevels::levels(const Array& arrays, const PackedFloat32Array& errors, bool pieces, double normal, double paint) {
	Dictionary result;
	if (arrays.size() != mesh_array::ARRAY_MAX) return result;
	const PackedVector3Array vertices = arrays[mesh_array::ARRAY_VERTEX];
	const PackedVector3Array normals = arrays[mesh_array::ARRAY_NORMAL];
	const PackedVector2Array paints = arrays[mesh_array::ARRAY_TEX_UV];
	const PackedVector2Array slots = arrays[mesh_array::ARRAY_TEX_UV2];
	const PackedInt32Array given = arrays[mesh_array::ARRAY_INDEX];
	const size_t count = size_t(vertices.size());
	if (count == 0 || given.size() < 3 || given.size() % 3 != 0) return result;
	if (size_t(normals.size()) != count || size_t(paints.size()) != count || (pieces && size_t(slots.size()) != count)) return result;
	std::map<int, std::vector<uint32_t>> parts;
	for (int64_t at = 0; at + 2 < given.size(); at += 3) {
		for (int64_t corner = at; corner < at + 3; ++corner)
			if (given[corner] < 0 || size_t(given[corner]) >= count) return result;
		const int slot = pieces ? int(std::lround(slots[given[at]].x)) : 0;
		for (int64_t corner = at; corner < at + 3; ++corner) parts[slot].push_back(uint32_t(given[corner]));
	}
	std::vector<float> places(count * 3), looks(count * 5);
	for (size_t at = 0; at < count; ++at) {
		for (int axis = 0; axis < 3; ++axis) {
			places[at * 3 + axis] = float(vertices[at][axis]);
			looks[at * 5 + axis] = float(normals[at][axis]);
		}
		looks[at * 5 + 3] = float(paints[at].x);
		looks[at * 5 + 4] = float(paints[at].y);
	}
	const auto put = [&](const std::vector<uint32_t>& from) {
		std::vector<uint32_t> order(from.size());
		meshopt_optimizeVertexCache(order.data(), from.data(), from.size(), count);
		PackedInt32Array to;
		to.resize(int64_t(order.size()));
		std::copy(order.begin(), order.end(), to.ptrw());
		return to;
	};
	std::vector<uint32_t> whole;
	for (const auto& part : parts) whole.insert(whole.end(), part.second.begin(), part.second.end());
	result["base"] = put(whole);
	Dictionary lods;
	size_t last = whole.size();
	for (const float error : errors) {
		std::vector<uint32_t> merged;
		for (const auto& [slot, indices] : parts) {
			// (the simplifier measures a mesh as if it were 1 wide, and its attributes' errors in that)
			Vector3 low = vertices[indices[0]], high = low;
			for (const uint32_t index : indices) {
				low = low.min(vertices[index]);
				high = high.max(vertices[index]);
			}
			const Vector3 size = high - low;
			const float width = std::max({float(size.x), float(size.y), float(size.z), 0.001f});
			const float by_normal = float(normal) / width / std::sqrt(2.0f), by_paint = float(paint) / width;
			const float weights[5] = {by_normal, by_normal, by_normal, by_paint, by_paint};
			std::vector<uint32_t> left(indices.size());
			left.resize(meshopt_simplifyWithAttributes(left.data(), indices.data(), indices.size(), places.data(), count, 12, looks.data(), 20, weights, 5, nullptr, 0, error,
				meshopt_SimplifyPermissive | meshopt_SimplifyErrorAbsolute | meshopt_SimplifySparse | meshopt_SimplifyPrune, nullptr));
			merged.insert(merged.end(), left.begin(), left.end());
		}
		if (merged.size() >= 3 && merged.size() * 10 < last * 8) {
			lods[error] = put(merged);
			last = merged.size();
		}
	}
	result["lods"] = lods;
	return result;
}

} // namespace godot
