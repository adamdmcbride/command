// Command Engine planetary recon (GPL v2 or later).
#pragma once
#include "commandsim/planet.h"

namespace commandsim {

// Positions are expressed in one planet's local frame, or in the celestial frame.
// The reference uses single precision and distinguishes sphere and capsule tangency.
inline bool ReconContact(DVec3 target, float targetRadius, DVec3 start, DVec3 end,
                         float sensorRadius, bool capsule) {
	float x = float(start.x), y = float(start.y), z = float(start.z);
	const float tx = float(target.x), ty = float(target.y), tz = float(target.z);
	if (capsule) {
		const float dx = float(end.x) - x, dy = float(end.y) - y, dz = float(end.z) - z;
		const float squared = dx * dx + dy * dy + dz * dz;
		if (squared > 0) {
			const float projection = ((tx - x) * dx + (ty - y) * dy + (tz - z) * dz) * (1.0f / squared);
			if (projection > 1) {
				x = float(end.x); y = float(end.y); z = float(end.z);
			} else if (projection >= 0) {
				x += projection * dx; y += projection * dy; z += projection * dz;
			}
		}
	}
	const float dx = x - tx, dy = y - ty, dz = z - tz;
	const float distance = dx * dx + dy * dy + dz * dz;
	const float reach = sensorRadius + targetRadius;
	return capsule ? distance < reach * reach : distance <= reach * reach;
}

} // namespace commandsim
