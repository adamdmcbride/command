// BAR native simulation, Lua host. Follows Recoil's rules (GPL v2 or later).
//
// Spring.Get/SetFeatureRotation, Get/SetFeatureDirection, GetUnitRotation:
// LuaSyncedRead's GetSolidObjectRotation and LuaSyncedCtrl's
// SetSolidObjectRotation / SetSolidObjectDirection, with the pieces of
// CMatrix44f, CQuaternion and CSolidObject they go through. A feature's three
// direction vectors are the Sim's (FeatureCombatState: what its hit volume
// and a client's model turn with; on a slope a feature that is not upright
// leans with the ground, as in Recoil). What Lua sets goes to the Sim with
// the heading that follows from it (Sim::SetFeatureDirVectors).
#include "streflop_cond.h"
#include "host_impl.h"

namespace barsim::lua {

namespace {

using Impl = LuaHost::Impl;

constexpr int ANGLE_P = 0, ANGLE_Y = 1, ANGLE_R = 2;

// CMatrix44f, column-major: m[0..2] x axis, m[4..6] y axis, m[8..10] z axis
struct Mat {
	float m[16] = {1, 0, 0, 0,  0, 1, 0, 0,  0, 0, 1, 0,  0, 0, 0, 1};
};

// SpringMath ClampRad
float ClampRad(float f) {
	f += 0.0f;
	f = f - math::TWOPI * math::floor(f / math::TWOPI);
	return f;
}

// CMatrix44f::RotateX / RotateY / RotateZ
void RotateX(Mat& mat, float angle) {
	float* m = mat.m;
	angle = ClampRad(angle);
	const float sr = math::sin(angle);
	const float cr = math::cos(angle);
	float a = m[4];
	m[4] = cr*a - sr*m[8];
	m[8] = sr*a + cr*m[8];
	a = m[5];
	m[5] = cr*a - sr*m[9];
	m[9] = sr*a + cr*m[9];
	a = m[6];
	m[ 6] = cr*a - sr*m[10];
	m[10] = sr*a + cr*m[10];
	a = m[7];
	m[ 7] = cr*a - sr*m[11];
	m[11] = sr*a + cr*m[11];
}

void RotateY(Mat& mat, float angle) {
	float* m = mat.m;
	angle = ClampRad(angle);
	const float sr = math::sin(angle);
	const float cr = math::cos(angle);
	float a = m[0];
	m[0] =  cr*a + sr*m[8];
	m[8] = -sr*a + cr*m[8];
	a = m[1];
	m[1] =  cr*a + sr*m[9];
	m[9] = -sr*a + cr*m[9];
	a = m[2];
	m[ 2] =  cr*a + sr*m[10];
	m[10] = -sr*a + cr*m[10];
	a = m[3];
	m[ 3] =  cr*a + sr*m[11];
	m[11] = -sr*a + cr*m[11];
}

void RotateZ(Mat& mat, float angle) {
	float* m = mat.m;
	angle = ClampRad(angle);
	const float sr = math::sin(angle);
	const float cr = math::cos(angle);
	float a = m[0];
	m[0] = cr*a - sr*m[4];
	m[4] = sr*a + cr*m[4];
	a = m[1];
	m[1] = cr*a - sr*m[5];
	m[5] = sr*a + cr*m[5];
	a = m[2];
	m[2] = cr*a - sr*m[6];
	m[6] = sr*a + cr*m[6];
	a = m[3];
	m[3] = cr*a - sr*m[7];
	m[7] = sr*a + cr*m[7];
}

// CMatrix44f::GetEulerAnglesRgtHand (eps = 0.01f, the declaration's default)
void EulerAnglesRgtHand(const float* m, float out[3], float eps = 0.01f) {
	float angles[2][3] = {{0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f}};
	float cosYaw[2] = {0.0f, 0.0f};
	float rotSum[2] = {0.0f, 0.0f};

	if ((eps * eps) > math::fabs(m[0 * 4 + 2] + 1.0f)) {
		angles[0][ANGLE_R] = 0.0f;
		angles[0][ANGLE_Y] = HALFPI;
		angles[0][ANGLE_P] = (angles[0][ANGLE_R] + math::atan2(m[1 * 4 + 0], m[2 * 4 + 0]));
		for (int i = 0; i < 3; i++) out[i] = angles[0][i];
		return;
	}

	if ((eps * eps) > math::fabs(m[0 * 4 + 2] - 1.0f)) {
		angles[0][ANGLE_R] = 0.0f;
		angles[0][ANGLE_Y] = (-HALFPI);
		angles[0][ANGLE_P] = (-angles[0][ANGLE_R] + math::atan2(-m[1 * 4 + 0], -m[2 * 4 + 0]));
		for (int i = 0; i < 3; i++) out[i] = angles[0][i];
		return;
	}

	angles[0][ANGLE_Y] = -math::asin(m[0 * 4 + 2]);
	angles[1][ANGLE_Y] = (math::PI - angles[0][ANGLE_Y]);

	cosYaw[0] = math::cos(angles[0][ANGLE_Y]);
	cosYaw[1] = math::cos(angles[1][ANGLE_Y]);

	angles[0][ANGLE_P] = math::atan2((m[1 * 4 + 2] / cosYaw[0]), (m[2 * 4 + 2] / cosYaw[0]));
	angles[1][ANGLE_P] = math::atan2((m[1 * 4 + 2] / cosYaw[1]), (m[2 * 4 + 2] / cosYaw[1]));

	angles[0][ANGLE_R] = math::atan2((m[0 * 4 + 1] / cosYaw[0]), (m[0 * 4 + 0] / cosYaw[0]));
	angles[1][ANGLE_R] = math::atan2((m[0 * 4 + 1] / cosYaw[1]), (m[0 * 4 + 0] / cosYaw[1]));

	rotSum[0] = math::fabs(angles[0][0]) + math::fabs(angles[0][1]) + math::fabs(angles[0][2]);
	rotSum[1] = math::fabs(angles[1][0]) + math::fabs(angles[1][1]) + math::fabs(angles[1][2]);

	// two solutions exist; choose the "shortest" rotation
	const int pick = (rotSum[0] > rotSum[1]) ? 1 : 0;
	for (int i = 0; i < 3; i++) out[i] = angles[pick][i];
}

// CMatrix44f::GetEulerAnglesLftHand: the right-handed angles of the transpose
void EulerAnglesLftHand(const Mat& mat, float out[3]) {
	Mat t;
	for (int c = 0; c < 4; c++) {
		for (int r = 0; r < 4; r++) t.m[c * 4 + r] = mat.m[r * 4 + c];
	}
	EulerAnglesRgtHand(t.m, out);
}

// CSolidObject::ComposeMatrix: (pos, -rightdir, updir, frontdir); only the rotation
Mat ObjectMatrix(const Vec3& front, const Vec3& right, const Vec3& up) {
	Mat mat;
	mat.m[0] = -right.x; mat.m[1] = -right.y; mat.m[2] = -right.z;
	mat.m[4] = up.x;     mat.m[5] = up.y;     mat.m[6] = up.z;
	mat.m[8] = front.x;  mat.m[9] = front.y;  mat.m[10] = front.z;
	return mat;
}

// The feature's direction vectors (CSolidObject::frontdir / rightdir / updir)
FeatureDirs DirsOf(Impl*, const Feature& f) {
	FeatureDirs d;
	d.front = f.cs.frontdir;
	d.right = f.cs.rightdir;
	d.up = f.cs.updir;
	return d;
}

// CSolidObject::SetHeadingFromDirection
int16_t HeadingFromDirs(const Sim& sim, const FeatureDirs& d) {
	// construct quaternion to describe rotation from uDir to UpVector
	float qx = -d.up.z, qy = 0.0f, qz = d.up.x, qr = 1.0f + d.up.y;
	// CQuaternion::ANormalize
	const float sqn = qx * qx + qy * qy + qz * qz + qr * qr;
	if (!(sqn < 1e-12f)) {
		const float inv = ISqrt(sqn);
		qx *= inv; qy *= inv; qz *= inv; qr *= inv;
	}
	// CQuaternion::Rotate
	const Vec3 u(qx, qy, qz);
	const Vec3& v = d.front;
	const Vec3 fDir = u * (2.0f * u.Dot(v)) + v * (qr * qr - u.Dot(u)) + u.Cross(v) * (2.0f * qr);
	return sim.HeadingFromVector(fDir.x, fDir.z);
}

// SetDirVectors / ForcedSpin, SetHeadingFromDirection, UpdateMidAndAimPos
void StoreDirs(Impl* impl, const Feature& f, const FeatureDirs& d SYNC_ONLY(, bool spin)) {
	// (kept for the host's part of the state hash: what Lua last gave it)
	impl->featureDirs[f.id] = d;
	impl->sim->SetFeatureDirVectors(f.id, d.front, d.right, d.up, HeadingFromDirs(*impl->sim, d) SYNC_ONLY(, spin));
}

const Feature* ParseFeature(lua_State* L, int index) {
	if (!lua_isnumber(L, index)) return nullptr;
	return Impl::Get(L)->sim->GetFeature(LuaToInt(L, index));
}

int PushRotation(lua_State* L, const Mat& mat) {
	float angles[3];
	EulerAnglesLftHand(mat, angles);
	lua_pushnumber(L, angles[ANGLE_P]);
	lua_pushnumber(L, angles[ANGLE_Y]);
	lua_pushnumber(L, angles[ANGLE_R]);
	return 3;
}

int GetFeatureRotation(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	const FeatureDirs d = DirsOf(Impl::Get(L), *f);
	return PushRotation(L, ObjectMatrix(d.front, d.right, d.up));
}

int GetUnitRotation(lua_State* L) {
	if (!lua_isnumber(L, 1)) return 0;
	const Unit* u = Impl::Get(L)->sim->GetUnit(LuaToInt(L, 1));
	if (u == nullptr) return 0;
	return PushRotation(L, ObjectMatrix(u->frontdir, u->rightdir, u->updir));
}

// front, right, up: the z, x and y axes of the transform matrix (x = -rightdir)
int GetFeatureDirection(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	const FeatureDirs d = DirsOf(Impl::Get(L), *f);
	lua_pushnumber(L, d.front.x); lua_pushnumber(L, d.front.y); lua_pushnumber(L, d.front.z);
	lua_pushnumber(L, -d.right.x); lua_pushnumber(L, -d.right.y); lua_pushnumber(L, -d.right.z);
	lua_pushnumber(L, d.up.x); lua_pushnumber(L, d.up.y); lua_pushnumber(L, d.up.z);
	return 9;
}

// SetSolidObjectRotation: CSolidObject::SetDirVectorsEuler (RotateEulerXYZ on
// an identity matrix, SetDirVectors, SetHeadingFromDirection)
int SetFeatureRotationAt(lua_State* L, const Feature* f, int index) {
	float angles[3];
	angles[ANGLE_P] = luaL_checknumber(L, index);
	angles[ANGLE_Y] = luaL_checknumber(L, index + 1);
	angles[ANGLE_R] = luaL_checknumber(L, index + 2);
	Mat mat;
	if (angles[ANGLE_P] != 0.0f) RotateX(mat, angles[ANGLE_P]);
	if (angles[ANGLE_Y] != 0.0f) RotateY(mat, angles[ANGLE_Y]);
	if (angles[ANGLE_R] != 0.0f) RotateZ(mat, angles[ANGLE_R]);
	FeatureDirs d;
	d.right = Vec3(-mat.m[0], -mat.m[1], -mat.m[2]);
	d.up = Vec3(mat.m[4], mat.m[5], mat.m[6]);
	d.front = Vec3(mat.m[8], mat.m[9], mat.m[10]);
	StoreDirs(Impl::Get(L), *f, d SYNC_ONLY(, false));
	return 0;
}

int SetFeatureRotation(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	return (f == nullptr) ? 0 : SetFeatureRotationAt(L, f, 2);
}

// LuaSyncedRead::GetFeatureVelocity
int GetFeatureVelocity(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	const Vec3 v(f->cs.speedX, f->speedY, f->cs.speedZ);
	lua_pushnumber(L, v.x);
	lua_pushnumber(L, v.y);
	lua_pushnumber(L, v.z);
	lua_pushnumber(L, v.Length());
	return 4;
}

// LuaSyncedCtrl::SetFeaturePhysics(featureID, pos xyz, velocity xyz, rotation
// xyz, drag xyz): SetSolidObjectPhysicalState (drag scales are not kept)
int SetFeaturePhysics(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	const int id = f->id;
	const Vec3 pos(float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)), float(luaL_checknumber(L, 4)));
	const Vec3 speed(float(luaL_checknumber(L, 5)), float(luaL_checknumber(L, 6)), float(luaL_checknumber(L, 7)));
	SetFeatureRotationAt(L, f, 8);
	Impl::Get(L)->sim->SetFeaturePosition(id, pos);
	Impl::Get(L)->sim->SetFeatureVelocity(id, speed);
	return 0;
}

// LuaSyncedCtrl::SetFeatureVelocity
int SetFeatureVelocity(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	constexpr float MAX_UNIT_SPEED = 1e3f;
	const Vec3 speed(std::clamp(float(luaL_checknumber(L, 2)), -MAX_UNIT_SPEED, MAX_UNIT_SPEED),
	                 std::clamp(float(luaL_checknumber(L, 3)), -MAX_UNIT_SPEED, MAX_UNIT_SPEED),
	                 std::clamp(float(luaL_checknumber(L, 4)), -MAX_UNIT_SPEED, MAX_UNIT_SPEED));
	Impl::Get(L)->sim->SetFeatureVelocity(f->id, speed);
	return 0;
}

// SetSolidObjectDirection: (front) alone is CFeature::ForcedSpin(newFrontDir),
// (front, right) is ForcedSpin(front, right)
int SetFeatureDirection(lua_State* L) {
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	const Vec3 newFrontDir = Vec3(float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)), float(luaL_checknumber(L, 4))).Normalized();
	if (math::fabs(newFrontDir.SqLength() - 1.0f) > 1e-4f) return luaL_error(L, "[SetFeatureDirection] Invalid front-direction (%f, %f, %f)", newFrontDir.x, newFrontDir.y, newFrontDir.z);
	FeatureDirs d;
	if (lua_isnumber(L, 5) && lua_isnumber(L, 6) && lua_isnumber(L, 7)) {
		const Vec3 newRightDir = Vec3(LuaToFloat(L, 5), LuaToFloat(L, 6), LuaToFloat(L, 7)).Normalized();
		if (math::fabs(newRightDir.SqLength() - 1.0f) > 1e-4f) return luaL_error(L, "[SetFeatureDirection] Invalid optional right-direction (%f, %f, %f)", newRightDir.x, newRightDir.y, newRightDir.z);
		// CSolidObject::ForcedSpin(newFrontDir, newRightDir)
		d.front = newFrontDir;
		d.right = newRightDir;
		d.up = newRightDir.Cross(newFrontDir).Normalized();
	} else {
		// CSolidObject::ForcedSpin(zdir): if zdir is parallel to world-y, the
		// inverse forward vector is the auxiliary instead of world up
		const float zdotup = newFrontDir.Dot(Vec3(0.0f, 1.0f, 0.0f));
		const Vec3 udir = (math::fabs(zdotup) >= 0.999f) ? Vec3(0.0f, 0.0f, -1.0f) : Vec3(0.0f, 1.0f, 0.0f);
		const Vec3 xdir = newFrontDir.Cross(udir).Normalized();
		const Vec3 ydir = xdir.Cross(newFrontDir).Normalized();
		d.front = newFrontDir;
		d.right = xdir;
		d.up = ydir;
	}
	StoreDirs(Impl::Get(L), *f, d SYNC_ONLY(, true));
	return 0;
}

// LuaSyncedCtrl::SetUnitPhysics(unitID, pos xyz, velocity xyz, rotation xyz[,
// drag xyz]): SetSolidObjectPhysicalState
int SetUnitPhysics(lua_State* L) {
	if (!lua_isnumber(L, 1)) return 0;
	Sim& sim = *Impl::Get(L)->sim;
	const Unit* u = sim.GetUnit(LuaToInt(L, 1));
	if (u == nullptr) return 0;
	const int id = u->id;
	const Vec3 pos(float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)), float(luaL_checknumber(L, 4)));
	const Vec3 speed(float(luaL_checknumber(L, 5)), float(luaL_checknumber(L, 6)), float(luaL_checknumber(L, 7)));
	float angles[3];
	angles[ANGLE_P] = luaL_checknumber(L, 8);
	angles[ANGLE_Y] = luaL_checknumber(L, 9);
	angles[ANGLE_R] = luaL_checknumber(L, 10);
	const auto drag = [L](int index, float v) { return std::clamp(lua_isnumber(L, index) ? LuaToFloat(L, index) : v, 0.0f, 1.0f); };
	const Vec3 dragScales(drag(11, u->dragScales.x), drag(12, u->dragScales.y), drag(13, u->dragScales.z));
	Mat mat;
	if (angles[ANGLE_P] != 0.0f) RotateX(mat, angles[ANGLE_P]);
	if (angles[ANGLE_Y] != 0.0f) RotateY(mat, angles[ANGLE_Y]);
	if (angles[ANGLE_R] != 0.0f) RotateZ(mat, angles[ANGLE_R]);
	sim.SetUnitDirVectors(id, Vec3(mat.m[8], mat.m[9], mat.m[10]), Vec3(-mat.m[0], -mat.m[1], -mat.m[2]), Vec3(mat.m[4], mat.m[5], mat.m[6]), true);
	sim.SetUnitPhysics(id, pos, speed, dragScales);
	return 0;
}

// LuaSyncedCtrl::SetUnitDirection(unitID, front xyz[, right xyz])
int SetUnitDirection(lua_State* L) {
	if (!lua_isnumber(L, 1)) return 0;
	Sim& sim = *Impl::Get(L)->sim;
	const Unit* u = sim.GetUnit(LuaToInt(L, 1));
	if (u == nullptr) return 0;
	const Vec3 front = Vec3(float(luaL_checknumber(L, 2)), float(luaL_checknumber(L, 3)), float(luaL_checknumber(L, 4))).Normalized();
	if (math::fabs(front.SqLength() - 1.0f) > 1e-4f) return luaL_error(L, "[SetUnitDirection] Invalid front-direction (%f, %f, %f)", front.x, front.y, front.z);
	if (lua_isnumber(L, 5) && lua_isnumber(L, 6) && lua_isnumber(L, 7)) {
		const Vec3 right = Vec3(LuaToFloat(L, 5), LuaToFloat(L, 6), LuaToFloat(L, 7)).Normalized();
		if (math::fabs(right.SqLength() - 1.0f) > 1e-4f) return luaL_error(L, "[SetUnitDirection] Invalid optional right-direction (%f, %f, %f)", right.x, right.y, right.z);
		if (math::fabs(front.Dot(right)) > 1e-4f) return luaL_error(L, "[SetUnitDirection] front and right vectors are not orthogonal");
		sim.SetUnitDirVectors(u->id, front, right, right.Cross(front).Normalized(), false);
		return 0;
	}
	// CSolidObject::ForcedSpin(zdir)
	const float zdotup = front.Dot(Vec3(0.0f, 1.0f, 0.0f));
	const Vec3 udir = (math::fabs(zdotup) >= 0.999f) ? Vec3(0.0f, 0.0f, -1.0f) : Vec3(0.0f, 1.0f, 0.0f);
	const Vec3 xdir = front.Cross(udir).Normalized();
	const Vec3 ydir = xdir.Cross(front).Normalized();
	sim.SetUnitDirVectors(u->id, front, xdir, ydir, false);
	return 0;
}

// LuaSyncedCtrl::SetUnitRotation(unitID, pitch, yaw, roll): SetSolidObjectRotation,
// CSolidObject::SetDirVectorsEuler (vectors, heading, facing, mid and aim points)
int SetUnitRotation(lua_State* L) {
	if (!lua_isnumber(L, 1)) return 0;
	Sim& sim = *Impl::Get(L)->sim;
	const Unit* u = sim.GetUnit(LuaToInt(L, 1));
	if (u == nullptr) return 0;
	float angles[3];
	angles[ANGLE_P] = luaL_checknumber(L, 2);
	angles[ANGLE_Y] = luaL_checknumber(L, 3);
	angles[ANGLE_R] = luaL_checknumber(L, 4);
	Mat mat;
	if (angles[ANGLE_P] != 0.0f) RotateX(mat, angles[ANGLE_P]);
	if (angles[ANGLE_Y] != 0.0f) RotateY(mat, angles[ANGLE_Y]);
	if (angles[ANGLE_R] != 0.0f) RotateZ(mat, angles[ANGLE_R]);
	sim.SetUnitDirVectors(u->id, Vec3(mat.m[8], mat.m[9], mat.m[10]), Vec3(-mat.m[0], -mat.m[1], -mat.m[2]), Vec3(mat.m[4], mat.m[5], mat.m[6]), true);
	return 0;
}

// LuaSyncedCtrl::SetFeatureHeadingAndUpDir(featureID, heading?, upx, upy, upz):
// SetSolidObjectHeadingAndUpDir (heading, UpdateDirVectors(up), facing, mid and
// aim points, UpdateTransform)
int SetFeatureHeadingAndUpDir(lua_State* L) {
	Impl* impl = Impl::Get(L);
	const Feature* f = ParseFeature(L, 1);
	if (f == nullptr) return 0;
	const int h = lua_isnoneornil(L, 2) ? f->heading : luaL_checkint(L, 2);
	const int16_t heading = int16_t(std::clamp(h, -32768, 32767));   // spring::SafeCast<short>
	Vec3 up(LuaToFloat(L, 3), LuaToFloat(L, 4), LuaToFloat(L, 5));
	if (up.SqLength() > 1e-12f) up = up.Normalized();
	if (math::fabs(up.SqLength() - 1.0f) > 1e-4f) {
		return luaL_error(L, "[%s] Invalid upward-direction (%f, %f, %f), id = %d, model = %s, teamID = %d", "SetSolidObjectHeadingAndUpDir",
		                  up.x, up.y, up.z, f->id, f->def->model.c_str(), f->team);
	}
	// CSolidObject::UpdateDirVectors(uDir)
	const Vec3 fDir = VectorFromHeading(heading);
	const Vec3 rDir(-fDir.z, 0.0f, fDir.x);
	Vec3 q(up.z, 0.0f, -up.x);
	float r = 1.0f + up.y;
	const float sqn = q.x * q.x + q.y * q.y + q.z * q.z + r * r;
	if (!(sqn < 1e-12f)) {
		const float inv = ISqrt(sqn);
		q = q * inv;
		r *= inv;
	}
	const auto rotate = [&](const Vec3& v) { return q * (2.0f * q.Dot(v)) + v * (r * r - q.Dot(q)) + q.Cross(v) * (2.0f * r); };
	FeatureDirs d;
	d.front = rotate(fDir);
	d.right = rotate(rDir);
	d.up = up;
	impl->featureDirs[f->id] = d;
	impl->sim->SetFeatureDirVectors(f->id, d.front, d.right, d.up, heading SYNC_ONLY(, false));
	return 0;
}

}  // namespace

void LuaHost::Impl::RegisterRotationApi() {
	lua_getglobal(L, "Spring");
	const auto reg = [this](const char* name, lua_CFunction fn) {
		lua_pushstring(L, name);
		lua_pushcfunction(L, fn);
		lua_rawset(L, -3);
	};
	reg("GetFeatureRotation", GetFeatureRotation);
	reg("GetFeatureDirection", GetFeatureDirection);
	reg("SetFeatureRotation", SetFeatureRotation);
	reg("SetFeatureDirection", SetFeatureDirection);
	reg("GetFeatureVelocity", GetFeatureVelocity);
	reg("SetFeatureVelocity", SetFeatureVelocity);
	reg("SetFeaturePhysics", SetFeaturePhysics);
	reg("GetUnitRotation", GetUnitRotation);
	reg("SetUnitPhysics", SetUnitPhysics);
	reg("SetUnitDirection", SetUnitDirection);
	reg("SetUnitRotation", SetUnitRotation);                     // lane L
	reg("SetFeatureHeadingAndUpDir", SetFeatureHeadingAndUpDir); // lane L
	lua_pop(L, 1);
}

}  // namespace barsim::lua
