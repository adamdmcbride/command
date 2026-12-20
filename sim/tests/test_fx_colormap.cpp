// Command presentation. Independent reference for the script's byte-level blend.
#include "../godot/fx_colormap.h"

#include <array>
#include <cstdio>
#include <limits>
#include <vector>

int main() {
	using barsim_godot::WriteColormap;
	int pixels = 0;
	for (const int width : {2, 3, 9, 128, 257}) {
		for (const int size : {4, 7, 8, 12, 17, 32, 64, 511, 4096}) {
			std::vector<float> values(size);
			for (int i = 0; i < size; ++i) values[i] = float((i * 139 + 11) % 801 - 145) / 510.0f;
			values[0] = 0.5f;
			std::vector<std::array<uint8_t, 4>> result;
			if (!WriteColormap(values.data(), size, width, [&](int x, const uint8_t* rgba) {
				if (x == int(result.size())) result.push_back({rgba[0], rgba[1], rgba[2], rgba[3]});
			}) || int(result.size()) != width) return 1;
			const int last = size / 4 - 1;
			for (int x = 0; x < width; ++x) {
				const double u = double(x) / double(width - 1);
				const int left = int(u * last);
				const int right = std::min(left + 1, last);
				const int blend = int((u * last - left) * 256.0);
				for (int c = 0; c < 4; ++c) {
					const auto byte = [&](int i) { return std::clamp(int(values[4 * i + c] * 255.0), 0, 255); };
					const int expected = (byte(left) * (256 - blend) + byte(right) * blend) / 256;
					if (result[x][c] != expected) {
						std::fprintf(stderr, "width=%d size=%d x=%d channel=%d\n", width, size, x, c);
						return 1;
					}
				}
				++pixels;
			}
		}
	}
	int writes = 0;
	const auto write = [&](int, const uint8_t*) { ++writes; };
	float input[8] = {};
	if (WriteColormap(nullptr, 4, 128, write) || WriteColormap(input, 3, 128, write) ||
	    WriteColormap(input, 8, 1, write) || WriteColormap(input, 4097, 128, write)) return 1;
	input[7] = std::numeric_limits<float>::infinity();
	if (WriteColormap(input, 8, 128, write) || writes) return 1;
	std::printf("FX_COLORMAP_PASS pixels=%d\n", pixels);
}
