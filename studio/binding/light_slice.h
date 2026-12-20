#pragma once
#include <algorithm>
#include <cstdint>
#include <stddef.h>
#include <vector>

namespace path_light {
// Both light transport passes read this buffer. Coalesce edits until the next
// reader, including unchanged records between the first and last edits.
struct LampEdits {
	size_t first = 0, end = 0;
	uint32_t uploads = 0;
	// Only the contiguous sweep proves every texel has seen the new lamps.
	// Near-camera work can visit the same texels any number of times.
	uint32_t covered = 0;
	bool changed = false;
	bool can_reuse() const { return !changed; }
	void swept(uint32_t count, uint32_t total) {
		if (!changed || end) return;
		if (count >= total - covered) changed = false;
		else covered += count;
	}
	void set(std::vector<float> &data, size_t index, const float (&colour)[4]) {
		const size_t at = 8 * index + 4;
		if (std::equal(colour, colour + 4, data.data() + at)) return;
		std::copy_n(colour, 4, data.data() + at);
		changed = true;
		covered = 0;
		first = end ? std::min(first, at) : at;
		end = std::max(end, at + 4);
	}
	template <typename Upload>
	bool flush(Upload upload) {
		if (!end) return true;
		if (!upload(first, end - first)) return false;
		end = 0;
		++uploads;
		return true;
	}
};
// The visibility pool contains unique indices. Visit it at most once, excluding
// the whole possible sweep so the sweep can absorb any unused near slots.
inline void select_near(const std::vector<uint32_t> &pool, uint32_t &next, uint32_t first, uint32_t total,
		uint32_t count, uint32_t wanted, std::vector<uint32_t> &out) {
	out.clear();
	if (!count || count >= total || pool.empty()) return;
	wanted = std::min(wanted, count - 1); // even at 100% near, the rest of the map makes progress
	for (auto left = pool.size(); left && out.size() < wanted; --left) {
		const uint32_t i = pool[next];
		if (++next == pool.size()) next = 0;
		const uint32_t offset = i >= first ? i - first : total - first + i;
		if (offset >= count) out.push_back(i);
	}
}
} // namespace path_light
