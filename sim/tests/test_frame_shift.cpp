// SPDX-License-Identifier: MIT
#include "../godot/frame_shift.h"

#include <bit>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <vector>

struct Velocity {
	float x, y, z;
};

template <typename T>
struct Packed {
	std::vector<T> data;
	int writes = 0;
	int64_t size() const { return int64_t(data.size()); }
	const T *ptr() const { return data.data(); }
	T *ptrw() { ++writes; return data.data(); }
};

int main() {
	int checks = 0;
	for (int stride : {0, 11, 12, 16, 20}) {
		for (int speeds : {0, 1, 3, 6, 10}) {
			for (double back : {0.0, 0.1, 1.0 / 3.0, 1.0}) {
				Packed<float> base;
				for (int i = 0; i < stride * 6 + 9; ++i) base.data.push_back(i % 5 ? float(i * 0.13) : -0.0f);
				Packed<Velocity> velocity;
				for (int i = 0; i < speeds; ++i)
					velocity.data.push_back(i % 2 ? Velocity{0.125f, -2.5f, 3.33f} : Velocity{});
				const auto original = base.data;
				const auto shifted = command::shifted_instances(base, stride, velocity, back);
				const bool moving = stride >= 12 && speeds >= 2 && back != 0;
				if (shifted.size() != base.size() || shifted.writes != int(moving) || base.writes != 0) return EXIT_FAILURE;
				for (int i = 0; i < base.size(); ++i) {
					float expected = original[i];
					if (moving && i / stride < std::min(speeds, 6) && (i / stride) % 2) {
						switch (i % stride) {
							case 3: expected = float(expected - 0.125f * back); break;
							case 7: expected = float(expected + 2.5f * back); break;
							case 11: expected = float(expected - 3.33f * back); break;
						}
					}
					if (std::bit_cast<uint32_t>(shifted.data[i]) != std::bit_cast<uint32_t>(expected) ||
					    std::bit_cast<uint32_t>(base.data[i]) != std::bit_cast<uint32_t>(original[i])) {
						std::fprintf(stderr, "stride=%d speeds=%d back=%g index=%d\n", stride, speeds, back, i);
						return EXIT_FAILURE;
					}
					++checks;
				}
			}
		}
	}
	const Packed<float> empty;
	const Packed<Velocity> still;
	if (command::shifted_instances(empty, std::numeric_limits<int64_t>::max(), still, 1.0).size()) return EXIT_FAILURE;
	std::printf("FRAME_SHIFT_PASS checks=%d\n", checks);
}
