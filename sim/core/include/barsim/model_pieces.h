// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// The piece hierarchy of a unit model, as far as unit scripts need it: Recoil's
// S3DModelPiece (static: name, parent, offset), LocalModel / LocalModelPiece
// (per unit: position, rotation, scale, visibility and the cached transforms)
// and the CQuaternion / Transform arithmetic those use. Nothing is drawn here;
// scripts move pieces, and the sim asks where a piece is (a factory's build
// spot, a builder's nano piece).
//
// Piece order is Recoil's LocalModel order: depth first, children in file
// order (LocalModel::CreateLocalModelPieces). The arithmetic keeps Recoil's
// order of operations; piece transforms are synced state.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "barsim/fmath.h"
#include "barsim/json.h"
#include "barsim/state_hash.h"

namespace barsim {

// CQuaternion (x, y, z imaginary, r real).
struct Quat {
	float x = 0.0f, y = 0.0f, z = 0.0f, r = 1.0f;

	// CQuaternion::FromEulerYPR: angles = (pitch, yaw, roll), R = R(roll) * R(pitch) * R(yaw)
	static Quat FromEulerYPR(const Vec3& angles);
	Quat operator*(const Quat& rhs) const;
	Vec3 Rotate(const Vec3& v) const;
};

// Recoil's Transform: rotate, then scale uniformly, then translate.
struct Transform {
	Quat r;
	Vec3 t;
	float s = 1.0f;

	Transform operator*(const Transform& childTra) const;
	Vec3 operator*(const Vec3& v) const;         // a position
	Vec3 MulDir(const Vec3& v) const;            // float4(v, 0): no translation
	// CMatrix44f, column major: m[0..2] = x axis, m[4..6] = y, m[8..10] = z, m[12..14] = position
	void ToMatrix(float m[16]) const;
};

// S3DModelPiece, the parts scripts depend on.
struct ModelPieceDef {
	std::string name;
	int parent = -1;
	Vec3 offset;                    // from the parent piece
	float scale = 1.0f;
	int numVertices = 0;
	int numIndices = 0;
	Vec3 vertex0, vertex1;          // first two vertices, for emit position and direction
	// S3DModelPiece::mins / maxs: the box around its vertices (DEF_MIN_SIZE /
	// DEF_MAX_SIZE without any); per-piece hit volumes are made of it
	Vec3 mins{10000.0f, 10000.0f, 10000.0f};
	Vec3 maxs{-10000.0f, -10000.0f, -10000.0f};
	std::vector<int> children;      // in file order

	Vec3 GetEmitPos() const;
	Vec3 GetEmitDir() const;
	bool HasGeometryData() const { return numIndices >= 3; }
};

struct ModelDef {
	std::string name;               // lower-case path, e.g. objects3d/units/armck.s3o
	float radius = 0.0f;
	float height = 0.0f;
	Vec3 mid;                       // the model's midpoint offset (S3DModel::relMidPos)
	std::vector<ModelPieceDef> pieces;   // piece 0 is the root
	// When the pieces are in pre-order (a piece's descendants follow it), the
	// end of each piece's subtree: its descendants are [i + 1, subtreeEnd[i]).
	// Empty when they are not, or before Finish.
	std::vector<int> subtreeEnd;

	// Fills `children` from the parent links and checks the order.
	bool Finish(std::string& error);
	// One entry of barsim.model_pieces.v1.
	bool LoadJson(std::string_view modelName, const Json& entry, std::string& error);
};

struct LocalModelPiece {            // (one cache line)
	Vec3 pos;                       // relative to the parent, starts as the piece's offset
	Vec3 rot;                       // radians, set by scripts
	float scale = 1.0f;
	int16_t scriptPieceIndex = -1;  // index into the script's piece table, -1 = not named by the script
	bool scriptSetVisible = true;   // (whether the transform is out of date: LocalModel::Dirty)
	Transform modelSpaceTra;        // relative to the model
};

// LocalModel: one unit's instance of a model. Pieces are addressed by index
// so the whole object can be copied.
struct LocalModel {
	const ModelDef* def = nullptr;
	std::vector<LocalModelPiece> pieces;

	void SetModel(const ModelDef* model);
	// Counts the transforms computed, from a number no other model has: while it is
	// the same and a piece is not dirty, the piece's transform is the same.
	uint64_t Version() const { return version_; }
	void NewVersion();
	bool HasPiece(int i) const { return i >= 0 && size_t(i) < pieces.size(); }

	// LocalModelPiece::SetPosition / SetRotation / SetScaling (anim-script only)
	void SetPosition(int piece, const Vec3& p);
	void SetRotation(int piece, const Vec3& r);
	void SetScaling(int piece, float s);
	void SetDirty(int piece);
	// LocalModelPiece::dirty, kept in a byte a piece beside the pieces: marking
	// a subtree touches a few bytes, not every piece's line
	bool Dirty(int piece) const { return dirty_[size_t(piece)] != 0; }
	void SetVisible(int piece, bool visible) {
		pieces[size_t(piece)].scriptSetVisible = visible;
		poseStale_ = true;
	}
	// Positions, angles, scales and visibility of all pieces for the state hash:
	// made again when one was set since (or when the sink is fresh, which finds out
	// if somebody set one another way). Only for one thread at a time.
	uint64_t PoseDigest(StateSink& sink) const;

	// On-demand reads; they bring the cached transforms up to date first
	// (LocalModelPiece::UpdateParentMatricesRec), which is why they are not const.
	const Transform& GetModelSpaceTransform(int piece);
	const float* GetModelSpaceMatrix(int piece);
	Vec3 GetAbsolutePos(int piece);                             // in the unit's own space (x mirrored, as Recoil)
	bool GetEmitDirPos(int piece, Vec3& emitPos, Vec3& emitDir);

	// CUnitScript::TickAllAnims' breadth-first pass over the tree. Nothing is
	// computed here: a piece's transforms are, when somebody asks for them (few
	// do: muzzles, hit volumes), from the same numbers and to the same bits.
	// All the pass leaves behind is how the root is to be computed: chained onto
	// an identity transform, as Recoil does it here and nowhere else (it can
	// turn a -0 into a +0).
	void UpdateDirtyTransforms() { if (!pieces.empty() && Dirty(0)) rootChained_ = true; }

	static Transform ComposeTransform(const Vec3& t, const Vec3& r, float s);

private:
	// modelSpaceTra as a matrix, made for the few who ask
	std::vector<std::array<float, 16>> matrices_;
	void Touch(int piece) { if (!Dirty(piece) || (piece == 0 && rootChained_)) SetDirty(piece); }
	void MarkDirty(int piece) { dirty_[size_t(piece)] = 1; }
	void ClearDirty(int piece) { dirty_[size_t(piece)] = 0; }
	void MarkDirtyRange(int begin, int end);
	void SetDirtyRec(int piece);
	std::vector<uint8_t> dirty_;    // a byte per piece: 1 = dirty
	void UpdateParentMatricesRec(int piece);
	void UpdateChildTransformRec(int piece, bool updateChildTransform);
	uint64_t version_ = 0;
	mutable uint64_t poseDigest_ = 0;
	mutable bool poseStale_ = true;
	bool rootChained_ = false;      // the root, still dirty, is as the last pass would have left it
};

}  // namespace barsim
