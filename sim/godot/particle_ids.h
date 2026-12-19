// Presentation only. Same ordered particle lanes as pi_particle_index_v1.gd.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>

namespace godot {

class BarParticleIds : public RefCounted {
	GDCLASS(BarParticleIds, RefCounted)

protected:
	static void _bind_methods() {
		ClassDB::bind_static_method("BarParticleIds", D_METHOD("indices_v1", "data", "rows"), &BarParticleIds::indices_v1);
	}

public:
	// A nil result requests the script implementation. The source may be a
	// compact live prefix or an older binding's full, sparsely occupied pool.
	static Variant indices_v1(const PackedByteArray &data, int64_t rows) {
		constexpr int max_rows = 8192, stride = 48 * sizeof(float), per_slot = 16;
		if (rows < 0 || rows > max_rows || data.size() < rows * stride || data.size() % stride != 0) return {};
		uint8_t counts[max_rows];
		int total = 0;
		const uint8_t *src = data.ptr();
		for (int i = 0; i < rows; ++i) {
			// PackedByteArray does not promise float alignment. Use the same
			// float -> double promotion as GDScript decode_float before subtraction.
			auto value = [src, i](int col) {
				float f;
				std::memcpy(&f, src + i * stride + col * sizeof(float), sizeof(float));
				return double(f);
			};
			const double kind = value(27);
			if (!std::isfinite(kind)) return {};
			int count = 1;
			if (kind <= 0.5) {
				count = 0;
			} else if (kind < 1.5) {
				const double lanes = value(7) - value(11);
				if (!std::isfinite(lanes) || std::abs(lanes) > INT32_MAX) return {};
				count = int(std::clamp(std::ceil(lanes), 0.0, double(per_slot)));
			} else if ((kind >= 2.5 && kind < 3.5) || (kind >= 4.5 && kind < 5.5)) {
				count = 3;
			} else if (kind >= 5.5 && kind < 6.5) {
				const double lanes = value(21);
				if (!std::isfinite(lanes) || std::abs(lanes) > INT32_MAX) return {};
				count = int(std::clamp(std::ceil(lanes), 1.0, double(per_slot)));
			} else if (kind >= 10.5) {
				count = 2;
			}
			counts[i] = uint8_t(count);
			total += count;
		}
		PackedFloat32Array ids;
		if (ids.resize(total) != 0) return {};
		float *dst = ids.ptrw();
		for (int i = 0; i < rows; ++i) {
			for (int j = 0; j < counts[i]; ++j) *dst++ = float(i * per_slot + j);
		}
		return ids;
	}
};

} // namespace godot
