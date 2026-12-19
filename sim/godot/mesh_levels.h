// Levels of detail of a mesh that is all hard edges and small islands of paint, where the engine's own find none: its
// corners may collapse across an edge or a seam, and what that does to the light and the paint counts as an error too
// (meshoptimizer's "permissive" way, MIT: the copy in studio/graphics/world/native/meshoptimizer). Only the indices are new: every corner left is
// one of the mesh's own. Knows no game and no simulation; any thread.
#pragma once

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>

namespace godot {

class MeshLevels : public RefCounted {
	GDCLASS(MeshLevels, RefCounted)

protected:
	static void _bind_methods();

public:
	// `arrays` of one indexed surface of triangles (Mesh.ARRAY_MAX of them). Corners of different UV2.x (where `pieces`)
	// move apart and stay apart. `errors`: how far off a level may be, in the mesh's units, finest first. `normal`,
	// `paint`: as far off as a corner is that faces 90 degrees away, or whose paint is a whole picture away.
	// -> {"base": the mesh's own indices in an order the card reads sooner, "lods": {error: indices}}; {} where it cannot.
	static Dictionary levels(const Array& arrays, const PackedFloat32Array& errors, bool pieces, double normal, double paint);
};

} // namespace godot
