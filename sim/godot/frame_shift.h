// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <cstdint>

namespace command {

// The caller supplies a copy-on-write float buffer and packed 3D velocities.
// Only the translation column of each complete MultiMesh row can move.
template <typename Buffer, typename Velocities>
Buffer shifted_instances(const Buffer &base, int64_t stride, const Velocities &velocities, double back) {
	if (back == 0.0 || stride < 12 || stride > base.size()) return base;
	const int64_t count = std::min<int64_t>(base.size() / stride, velocities.size());
	Buffer result = base;
	float *out = nullptr;
	const auto *speed = velocities.ptr();
	for (int64_t i = 0; i < count; ++i) {
		const auto &v = speed[i];
		if (v.x == 0 && v.y == 0 && v.z == 0) continue;
		if (!out) out = result.ptrw();
		float *row = out + i * stride;
		// GDScript computes the displacement in double before packing to float.
		row[3] = float(row[3] - v.x * back);
		row[7] = float(row[7] - v.y * back);
		row[11] = float(row[11] - v.z * back);
	}
	return result;
}

}  // namespace command
