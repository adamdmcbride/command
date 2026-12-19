#include "../adapter_count.h"

using CommandAdapter::single_v3d;
constexpr bool detected(std::string_view name) {
	return single_v3d(1, 0x14e4, name, -1, false, false, true);
}
static_assert(detected("V3D 7.1"));
static_assert(detected("V3D 7.1.10.2"));
static_assert(!detected("V3D 7.10"));
static_assert(!detected("V3D 7.1."));
static_assert(!detected("V3D 7.1.x"));
static_assert(!detected("V3D 7.1..1"));
static_assert(!detected(""));
constexpr bool matrix() {
	for (unsigned count = 0; count < 4; ++count) {
		for (unsigned flags = 0; flags < 32; ++flags) {
			bool result = single_v3d(count, (flags & 1) ? 1 : 0x14e4, "V3D 7.1",
					(flags & 2) ? 0 : -1, flags & 4, flags & 8, !(flags & 16));
			if (result != (count == 1 && flags == 0)) {
				return false;
			}
		}
	}
	return true;
}
static_assert(matrix());
