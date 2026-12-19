// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Model piece hierarchy: Recoil's CQuaternion, Transform, S3DModelPiece and
// LocalModel / LocalModelPiece, reduced to what unit scripts read and write.
// The float arithmetic is written out in Recoil's order of operations; do not
// regroup it.
#include "barsim/model_pieces.h"

#include <cstddef>
#include <algorithm>
#include <cstring>
#include <atomic>

namespace barsim {

namespace {

// float * float3 and float3 * float in Recoil are both component-wise
Vec3 Scale(float f, const Vec3& v) { return {v.x * f, v.y * f, v.z * f}; }

}  // namespace

// CQuaternion::FromEulerYPR
Quat Quat::FromEulerYPR(const Vec3& angles) {
	float sp, cp, sy, cy, sr, cr;
	SinCos(angles.x * 0.5f, sp, cp);
	SinCos(angles.y * 0.5f, sy, cy);
	SinCos(angles.z * 0.5f, sr, cr);

	Quat q;
	q.x = cr * cy * sp + cp * sr * sy;
	q.y = cp * cr * sy - cy * sp * sr;
	q.z = cp * cy * sr - cr * sp * sy;
	q.r = cp * cr * cy + sp * sr * sy;
	return q;
}

// CQuaternion::operator*(const CQuaternion&)
Quat Quat::operator*(const Quat& rhs) const {
	const float c0 = (y * rhs.z) - (z * rhs.y);
	const float c1 = (z * rhs.x) - (x * rhs.z);
	const float c2 = (x * rhs.y) - (y * rhs.x);

	Quat q;
	q.x = r * rhs.x + rhs.r * x + c0;
	q.y = r * rhs.y + rhs.r * y + c1;
	q.z = r * rhs.z + rhs.r * z + c2;
	q.r = r * rhs.r - (x * rhs.x + y * rhs.y + z * rhs.z);
	return q;
}

// CQuaternion::Rotate
Vec3 Quat::Rotate(const Vec3& v) const {
	const Vec3 u{x, y, z};
	return Scale(2.0f * u.Dot(v), u)
		+ Scale(r * r - u.Dot(u), v)
		+ Scale(2.0f * r, u.Cross(v));
}

// Transform::operator*(const Transform&): chain a child onto this
Transform Transform::operator*(const Transform& childTra) const {
	Transform out;
	out.r = r * childTra.r;
	out.t = t + r.Rotate(Scale(s, childTra.t));
	out.s = s * childTra.s;
	return out;
}

Vec3 Transform::operator*(const Vec3& v) const {
	return r.Rotate(v * s) + t;
}

Vec3 Transform::MulDir(const Vec3& v) const {
	return r.Rotate(v * s) + t * 0.0f;
}

// Transform::ToMatrix: CQuaternion::ToRotMatrix, then Scale, then SetPos
void Transform::ToMatrix(float m[16]) const {
	const float qxx = r.x * r.x;
	const float qyy = r.y * r.y;
	const float qzz = r.z * r.z;
	const float qxz = r.x * r.z;
	const float qxy = r.x * r.y;
	const float qyz = r.y * r.z;
	const float qrx = r.r * r.x;
	const float qry = r.r * r.y;
	const float qrz = r.r * r.z;

	m[0] = 1.0f - 2.0f * (qyy + qzz); m[1] = 2.0f * (qxy + qrz);        m[2] = 2.0f * (qxz - qry);         m[3] = 0.0f;
	m[4] = 2.0f * (qxy - qrz);        m[5] = 1.0f - 2.0f * (qxx + qzz); m[6] = 2.0f * (qyz + qrx);         m[7] = 0.0f;
	m[8] = 2.0f * (qxz + qry);        m[9] = 2.0f * (qyz - qrx);        m[10] = 1.0f - 2.0f * (qxx + qyy); m[11] = 0.0f;
	for (int i = 0; i < 12; ++i) m[i] *= s;
	m[12] = t.x; m[13] = t.y; m[14] = t.z; m[15] = 1.0f;
}

// S3DModelPiece::GetEmitPos
Vec3 ModelPieceDef::GetEmitPos() const {
	if (numVertices <= 1) return Vec3();
	return vertex0;
}

// S3DModelPiece::GetEmitDir
Vec3 ModelPieceDef::GetEmitDir() const {
	if (numVertices == 0) return Vec3(0.0f, 0.0f, 1.0f);
	if (numVertices == 1) return vertex0;
	return vertex1 - vertex0;
}

bool ModelDef::Finish(std::string& error) {
	if (pieces.empty()) { error = "model " + name + ": no pieces"; return false; }
	for (ModelPieceDef& p : pieces) p.children.clear();
	for (size_t i = 0; i < pieces.size(); ++i) {
		const int parent = pieces[i].parent;
		if (i == 0) {
			if (parent != -1) { error = "model " + name + ": piece 0 must be the root"; return false; }
			continue;
		}
		// depth-first order: a parent always comes before its children
		if (parent < 0 || size_t(parent) >= i) { error = "model " + name + ": piece order is not depth first"; return false; }
		pieces[size_t(parent)].children.push_back(int(i));
	}
	// pre-order: every piece in [i + 1, end of its subtree) has its parent in
	// [i, itself); then marking a subtree is marking a range
	const size_t n = pieces.size();
	subtreeEnd.assign(n, 0);
	for (size_t i = 0; i < n; ++i) subtreeEnd[i] = int(i + 1);
	for (size_t j = n; j-- > 1;) {
		const size_t p = size_t(pieces[j].parent);
		subtreeEnd[p] = std::max(subtreeEnd[p], subtreeEnd[j]);
	}
	for (size_t i = 0; i < n && !subtreeEnd.empty(); ++i) {
		for (size_t j = i + 1; j < size_t(subtreeEnd[i]); ++j) {
			if (size_t(pieces[j].parent) < i) { subtreeEnd.clear(); break; }
		}
	}
	return true;
}

bool ModelDef::LoadJson(std::string_view modelName, const Json& entry, std::string& error) {
	name = std::string(modelName);
	radius = entry.Float("radius", 0.0f);
	height = entry.Float("height", 0.0f);
	pieces.clear();
	auto vec = [](const Json& a) {
		Vec3 v;
		if (a.IsArray() && a.array.size() >= 3) v = Vec3(float(a.array[0].number), float(a.array[1].number), float(a.array[2].number));
		return v;
	};
	mid = vec(entry["mid"]);
	for (const Json& p : entry["pieces"].array) {
		ModelPieceDef d;
		d.name = p.Str("name", "");
		d.parent = p.Int("parent", -1);
		d.offset = vec(p["offset"]);
		d.numVertices = p.Int("numVertices", 0);
		d.numIndices = p.Int("numIndices", 0);
		const Json& verts = p["vertices"];
		if (verts.IsArray() && verts.array.size() >= 1) d.vertex0 = vec(verts.array[0]);
		if (verts.IsArray() && verts.array.size() >= 2) d.vertex1 = vec(verts.array[1]);
		if (p.Has("mins") && p.Has("maxs")) { d.mins = vec(p["mins"]); d.maxs = vec(p["maxs"]); }
		pieces.push_back(std::move(d));
	}
	return Finish(error);
}

// S3DModelPiece::ComposeTransform, without baked rotations (s3o has none):
// T(offset + script) * R(script) * S
Transform LocalModel::ComposeTransform(const Vec3& t, const Vec3& r, float s) {
	// CQuaternion::FromEulerYPRNeg(-r) == FromEulerYPR(r)
	const Quat q = Quat::FromEulerYPR(-(-r));
	// Transform{identity, t, 1} * Transform{q, 0, s}, with what is 1 and 0 there
	// written out (the additions of zeros stay: they decide the sign of a zero)
	Transform out;
	const float zr = q.r * 0.0f;
	out.r.x = q.x + zr + (0.0f * q.z - 0.0f * q.y);
	out.r.y = q.y + zr + (0.0f * q.x - 0.0f * q.z);
	out.r.z = q.z + zr + (0.0f * q.y - 0.0f * q.x);
	out.r.r = q.r - (0.0f * q.x + 0.0f * q.y + 0.0f * q.z);
	out.t = t + Vec3(0.0f, 0.0f, 0.0f);
	out.s = s;
	return out;
}

void LocalModel::NewVersion() {
	static std::atomic<uint64_t> models{0};
	version_ = (models.fetch_add(1, std::memory_order_relaxed) + 1) << 32;
}

void LocalModel::SetModel(const ModelDef* model) {
	NewVersion();
	poseStale_ = true;
	def = model;
	pieces.clear();
	rootChained_ = false;
	matrices_.clear();
	dirty_.clear();
	if (def == nullptr) return;
	pieces.resize(def->pieces.size());
	// (every piece starts dirty, as LocalModelPiece does)
	dirty_.assign(pieces.size(), 1);
	for (size_t i = 0; i < pieces.size(); ++i) {
		LocalModelPiece& p = pieces[i];
		p.pos = def->pieces[i].offset;
		p.scale = def->pieces[i].scale;
		p.scriptPieceIndex = int16_t(i);
	}
	UpdateChildTransformRec(0, false);
}

// LocalModelPiece::SetDirty. A dirty piece's descendants are all dirty (a
// piece is cleaned only after its parent), so this marks the whole subtree.
void LocalModel::SetDirty(int piece) {
	if (piece == 0) rootChained_ = false;
	if (def->subtreeEnd.size() == pieces.size()) {
		MarkDirtyRange(piece, def->subtreeEnd[size_t(piece)]);
	} else {
		SetDirtyRec(piece);
	}
}

void LocalModel::SetDirtyRec(int piece) {
	MarkDirty(piece);
	for (int child : def->pieces[size_t(piece)].children) {
		if (Dirty(child)) continue;
		SetDirtyRec(child);
	}
}

void LocalModel::MarkDirtyRange(int begin, int end) {
	if (begin < end) std::memset(dirty_.data() + begin, 1, size_t(end - begin));
}

uint64_t LocalModel::PoseDigest(StateSink& sink) const {
	if (!poseStale_ && !sink.Fresh()) return poseDigest_;
	StateSink part(STATE_HASH_VERSION);
	static_assert(offsetof(LocalModelPiece, rot) == offsetof(LocalModelPiece, pos) + 12 && offsetof(LocalModelPiece, scale) == offsetof(LocalModelPiece, pos) + 24);
	for (const LocalModelPiece& p : pieces) part.Pose(&p.pos.x, p.scriptSetVisible);
	const uint64_t digest = part.Finish();
	if (!poseStale_ && digest != poseDigest_) sink.Fault();
	poseDigest_ = digest;
	poseStale_ = false;
	return digest;
}

// LocalModelPiece::SetFloat3
void LocalModel::SetPosition(int piece, const Vec3& p) {
	LocalModelPiece& lp = pieces[size_t(piece)];
	if (!lp.pos.Same(p)) Touch(piece);
	poseStale_ = true;
	lp.pos = p;
}

void LocalModel::SetRotation(int piece, const Vec3& r) {
	LocalModelPiece& lp = pieces[size_t(piece)];
	if (!lp.rot.Same(r)) Touch(piece);
	poseStale_ = true;
	lp.rot = r;
}

// LocalModelPiece::SetFloat
void LocalModel::SetScaling(int piece, float s) {
	LocalModelPiece& lp = pieces[size_t(piece)];
	if (!(lp.scale == s)) Touch(piece);
	poseStale_ = true;
	lp.scale = s;
}

// LocalModelPiece::UpdateParentMatricesRec
void LocalModel::UpdateParentMatricesRec(int piece) {
	const int parent = def->pieces[size_t(piece)].parent;
	if (parent != -1 && Dirty(parent)) UpdateParentMatricesRec(parent);

	LocalModelPiece& lp = pieces[size_t(piece)];
	ClearDirty(piece);
	++version_;
	const Transform own = ComposeTransform(lp.pos, lp.rot, lp.scale);
	if (parent != -1) {
		lp.modelSpaceTra = pieces[size_t(parent)].modelSpaceTra * own;
	} else {
		lp.modelSpaceTra = rootChained_ ? Transform() * own : own;
		rootChained_ = false;
	}
}

// LocalModelPiece::UpdateChildTransformRec
void LocalModel::UpdateChildTransformRec(int piece, bool updateChildTransform) {
	LocalModelPiece& lp = pieces[size_t(piece)];
	const int parent = def->pieces[size_t(piece)].parent;
	if (Dirty(piece)) {
		ClearDirty(piece);
		updateChildTransform = true;
	}
	if (updateChildTransform) {
		const Transform own = ComposeTransform(lp.pos, lp.rot, lp.scale);
		if (parent != -1) {
			lp.modelSpaceTra = pieces[size_t(parent)].modelSpaceTra * own;
		} else {
			lp.modelSpaceTra = own;
		}
	}
	for (int child : def->pieces[size_t(piece)].children) UpdateChildTransformRec(child, updateChildTransform);
}

const Transform& LocalModel::GetModelSpaceTransform(int piece) {
	if (Dirty(piece)) UpdateParentMatricesRec(piece);
	return pieces[size_t(piece)].modelSpaceTra;
}

const float* LocalModel::GetModelSpaceMatrix(int piece) {
	if (Dirty(piece)) UpdateParentMatricesRec(piece);
	matrices_.resize(pieces.size());
	float* const m = matrices_[size_t(piece)].data();
	pieces[size_t(piece)].modelSpaceTra.ToMatrix(m);
	return m;
}

// LocalModelPiece::GetAbsolutePos: model space with x mirrored (WORLD_TO_OBJECT_SPACE)
Vec3 LocalModel::GetAbsolutePos(int piece) {
	const Vec3& t = GetModelSpaceTransform(piece).t;
	return {t.x * -1.0f, t.y * 1.0f, t.z * 1.0f};
}

// LocalModelPiece::GetEmitDirPos
bool LocalModel::GetEmitDirPos(int piece, Vec3& emitPos, Vec3& emitDir) {
	if (def == nullptr || !HasPiece(piece)) return false;
	const ModelPieceDef& original = def->pieces[size_t(piece)];
	const Transform& tra = GetModelSpaceTransform(piece);
	const Vec3 p = tra * original.GetEmitPos();
	const Vec3 d = tra.MulDir(original.GetEmitDir());
	emitPos = Vec3(p.x * -1.0f, p.y * 1.0f, p.z * 1.0f);
	emitDir = Vec3(d.x * -1.0f, d.y * 1.0f, d.z * 1.0f);
	return true;
}

}  // namespace barsim
