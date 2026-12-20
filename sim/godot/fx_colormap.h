// Command presentation. Match CColorMap's byte conversion and fixed-point blend.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace barsim_godot {

template <class Write>
bool WriteColormap(const float* values, int64_t size, int width, Write write) {
	// parse_colormap stops at 4096 numbers and ignores any incomplete last color.
	if (!values || size < 4 || size > 4096 || width < 2) return false;
	const int last = int(size / 4) - 1;
	uint8_t stops[4096];
	for (int i = 0; i < (last + 1) * 4; ++i) {
		const double channel = double(values[i]) * 255.0;
		if (!std::isfinite(channel) || std::abs(channel) >= 0x1p63) return false;
		stops[i] = uint8_t(std::clamp(channel, 0.0, 255.0));
	}
	for (int x = 0; x < width; ++x) {
		// Divide before multiplying, just like the script at exact stop boundaries.
		const double pos = (double(x) / double(width - 1)) * last;
		const int first = int(pos);
		const int second = std::min(first + 1, last);
		const int weight = int((pos - first) * 256.0);
		uint8_t pixel[4];
		for (int c = 0; c < 4; ++c)
			pixel[c] = uint8_t((stops[4 * first + c] * (256 - weight) + stops[4 * second + c] * weight) >> 8);
		write(x, pixel);
	}
	return true;
}

}  // namespace barsim_godot
