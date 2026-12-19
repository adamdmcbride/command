// Command native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Mat44's operations (System/Matrix44f.cpp), inline: the ray tests call them
// for every unit along a line of fire. Included by combat.h.
#pragma once

#include <utility>

namespace commandsim {

inline Mat44::Mat44(const Vec3& pos, const Vec3& x, const Vec3& y, const Vec3& z) {
	// column-major!
	m[0] = x.x;   m[4] = y.x;   m[ 8] = z.x;   m[12] = pos.x;
	m[1] = x.y;   m[5] = y.y;   m[ 9] = z.y;   m[13] = pos.y;
	m[2] = x.z;   m[6] = y.z;   m[10] = z.z;   m[14] = pos.z;
	m[3] = 0.0f;  m[7] = 0.0f;  m[11] = 0.0f;  m[15] = 1.0f;
}

inline Mat44& Mat44::Translate(const Vec3& v) {
	const float x = v.x, y = v.y, z = v.z;
	m[12] += (x * m[0] + y * m[4] + z * m[ 8]);
	m[13] += (x * m[1] + y * m[5] + z * m[ 9]);
	m[14] += (x * m[2] + y * m[6] + z * m[10]);
	m[15] += (x * m[3] + y * m[7] + z * m[11]);
	return *this;
}

inline Mat44& Mat44::InvertAffineInPlace() {
	// transpose the rotation
	std::swap(m[1], m[4]);
	std::swap(m[2], m[8]);
	std::swap(m[6], m[9]);

	// get the inverse translation
	const Vec3 t(-m[12], -m[13], -m[14]);

	// do the actual inversion
	m[12] = t.x * m[0] + t.y * m[4] + t.z * m[ 8];
	m[13] = t.x * m[1] + t.y * m[5] + t.z * m[ 9];
	m[14] = t.x * m[2] + t.y * m[6] + t.z * m[10];
	return *this;
}

// CMatrix44f::operator*(const float3&)
inline Vec3 Mat44::Mul(const Vec3& v) const {
	const float x = v.x * m[0] + v.y * m[4] + v.z * m[ 8] + m[12];
	const float y = v.x * m[1] + v.y * m[5] + v.z * m[ 9] + m[13];
	const float z = v.x * m[2] + v.y * m[6] + v.z * m[10] + m[14];
	return {x, y, z};
}

// CMatrix44f::operator*(const CMatrix44f&)
inline Mat44 Mat44::Mul(const Mat44& o) const {
	Mat44 r;
	for (int c = 0; c < 16; c += 4) {
		const float m0 = o.m[c], m1 = o.m[c + 1], m2 = o.m[c + 2], m3 = o.m[c + 3];
		r.m[c    ] = m[0] * m0 + m[4] * m1 + m[ 8] * m2 + m[12] * m3;
		r.m[c + 1] = m[1] * m0 + m[5] * m1 + m[ 9] * m2 + m[13] * m3;
		r.m[c + 2] = m[2] * m0 + m[6] * m1 + m[10] * m2 + m[14] * m3;
		r.m[c + 3] = m[3] * m0 + m[7] * m1 + m[11] * m2 + m[15] * m3;
	}
	return r;
}

}  // namespace commandsim
