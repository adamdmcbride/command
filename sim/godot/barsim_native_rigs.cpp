// BAR native simulation, Godot binding. Follows Recoil's rules (GPL v2 or later).
//
// Piece poses written straight onto a client's model nodes. The row-shaped
// poses (unit_piece_pose) go through GDScript matrix by matrix, which a few
// hundred units cannot afford thirty times a second; a rig is the same pose,
// each piece relative to its parent, set on the piece's own pivot node.
// Presentation only: the sim is read, never written.
#include "barsim_native.h"
#include "motion_batch.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstring>
#include <utility>
#include <sys/stat.h>

#ifdef __APPLE__
#include <pthread.h>
#include <pthread/qos.h>
#endif

#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/core/math.hpp>
#include <godot_cpp/core/object.hpp>

namespace godot {

namespace {

constexpr float RIG_TELEPORT = 16.0f;    // elmos beyond what its speed explains before a move counts as a jump
constexpr float RIG_MARGIN = 320.0f;      // how far off the screen a unit's middle may be and still show
constexpr int SKIN_TEXTURE_WIDTH = 1024;
constexpr int RIG_BLEND_GAP = 4;          // frames between two samples that are still blended

Transform3D to_transform(const barsim::LocalModelPiece& p) {
	float m[16];
	barsim::LocalModel::ComposeTransform(p.pos, p.rot, std::abs(p.scale) < 1e-4f ? 1e-4f : p.scale).ToMatrix(m);
	return Transform3D(Basis(Vector3(m[0], m[1], m[2]), Vector3(m[4], m[5], m[6]), Vector3(m[8], m[9], m[10])), Vector3(m[12], m[13], m[14]));
}

}  // namespace

const BarSimNative::RigLists& BarSimNative::rig_lists() const {
	if (!rigs_changed_) return rig_lists_;
	rigs_changed_ = false;
	RigLists& of = rig_lists_;
	of.all.clear();
	of.lit.clear();
	of.hot.clear();
	of.jets.clear();
	for (const auto& entry : rigs_) {
		const std::pair<int, UnitRig*> one(entry.first, const_cast<UnitRig*>(&entry.second));
		of.all.push_back(one);
		if (!one.second->lamps.empty()) of.lit.push_back(one);
		if (!one.second->heats.empty()) of.hot.push_back(one);
		if (one.second->jet_count > 0) of.jets.push_back(one);
	}
	return of;
}

// One rig come, gone or changed: its own place in the lists is put right. (Every rig read
// again for each unit that died cost a millisecond a frame in a battle of ten thousand.)
void BarSimNative::relist(int id) {
	if (rigs_changed_) return;             // (all of them are to be read again as it is)
	const auto it = rigs_.find(id);
	UnitRig* rig = it == rigs_.end() ? nullptr : &it->second;
	using Entry = std::pair<int, UnitRig*>;
	const auto put = [&](std::vector<Entry>& list, bool wanted) {
		const auto at = std::lower_bound(list.begin(), list.end(), id, [](const Entry& one, int other) { return one.first < other; });
		const bool there = at != list.end() && at->first == id;
		if (there && wanted) at->second = rig;
		else if (there) list.erase(at);
		else if (wanted) list.insert(at, Entry(id, rig));
	};
	put(rig_lists_.all, rig != nullptr);
	put(rig_lists_.lit, rig != nullptr && !rig->lamps.empty());
	put(rig_lists_.hot, rig != nullptr && !rig->heats.empty());
	put(rig_lists_.jets, rig != nullptr && rig->jet_count > 0);
}

BarSimNative::UnitRig* BarSimNative::rig_of(int64_t unit_id) {
	ahead_.Settle();                      // (the step writes what is read here)
	touch_rigs();
	const int32_t generation = size_t(unit_id) < unit_generations_.size() ? unit_generations_[size_t(unit_id)] : 0;
	auto it = rigs_.find(int(unit_id));
	if (it == rigs_.end() || it->second.generation != generation) {
		if (it != rigs_.end()) {
			leave_batches(it->second);
			free_skin(it->second);
		}
		rigs_[int(unit_id)] = UnitRig();
		relist(int(unit_id));
		it = rigs_.find(int(unit_id));
		it->second.generation = generation;
	}
	return &it->second;
}

bool BarSimNative::bind_unit_rig(int64_t unit_id, const Array& pivots, const Array& meshes) {
	if (!sim_ || unit_id < 0 || pivots.size() != meshes.size()) return false;
	const barsim::Unit* u = sim_->GetUnit(int(unit_id));
	const barsim::CUnitScript* script = sim_->UnitScript(int(unit_id));
	if (u == nullptr || script == nullptr || int64_t(script->localModel.pieces.size()) != pivots.size()) return false;
	std::vector<RigPiece> pieces;
	for (int64_t i = 0; i < pivots.size(); ++i) {
		const Node3D* pivot = Object::cast_to<Node3D>(static_cast<Object*>(pivots[i]));
		if (pivot == nullptr) return false;
		const Node3D* mesh = Object::cast_to<Node3D>(static_cast<Object*>(meshes[i]));
		RigPiece piece;
		piece.pivot = pivot->get_instance_id();
		piece.mesh = mesh != nullptr ? uint64_t(mesh->get_instance_id()) : 0;
		piece.parent = script->localModel.def != nullptr ? script->localModel.def->pieces[size_t(i)].parent : -1;
		pieces.push_back(piece);
	}
	UnitRig* rig = rig_of(unit_id);
	rig->pieces = std::move(pieces);
	rig->calm = false;
	find_legs(*rig, script->localModel.def);
	find_glance(*rig, script->localModel.def);
	find_lamps(*rig, u->def != nullptr ? u->def->name : std::string(), script->localModel.def);
	find_jets(*rig, u->def != nullptr ? u->def->name : std::string(), script->localModel.def);
	rig->jets_on_ground = rig->jets_tabled && u->def != nullptr && !u->def->canFly;   // (the Torch: its flames while it moves)
	rig->frame = -1;
	rig->batched = false;
	relist(int(unit_id));                  // (it has lights now, or engines)
	return true;
}

bool BarSimNative::bind_unit_body(int64_t unit_id, Object* node, Object* model_root) {
	if (!sim_ || unit_id < 0 || sim_->GetUnit(int(unit_id)) == nullptr || Object::cast_to<Node3D>(node) == nullptr) return false;
	UnitRig* rig = rig_of(unit_id);
	rig->node = node->get_instance_id();
	rig->body = Object::cast_to<Node3D>(node);
	rig->root = Object::cast_to<Node3D>(model_root) != nullptr ? uint64_t(model_root->get_instance_id()) : 0;
	rig->body_known = false;
	rig->calm = false;
	return true;
}

// What drew the unit until now has to be filled again without it.
void BarSimNative::leave_batches(UnitRig& rig) {
	if (!rig.batched) return;
	for (const RigPiece& piece : rig.pieces)
		if (piece.batch >= 0) rig_batches_[size_t(piece.batch)].dirty = true;
	for (int skin : rig.skins) rig_skins_[size_t(skin)].dirty = true;
}

void BarSimNative::free_skin(UnitRig& rig) {
	if (rig.block >= 0) skin_free_[1 + rig.slots * 3].push_back(rig.block);
	rig.block = -1;
	rig.slots = 0;
	rig.skins.clear();
	rig.skinned = false;
}

bool BarSimNative::set_unit_skin(int64_t unit_id, const PackedInt32Array& skins, const PackedInt32Array& slot_of_piece, const Array& mesh_transforms, const Transform3D& root, const Color& color, double damage) {
	auto it = rigs_.find(int(unit_id));
	if (it == rigs_.end()) return false;
	if (skins.is_empty()) return set_unit_batches(unit_id, PackedInt32Array(), Array(), root);
	UnitRig& rig = it->second;
	if (size_t(slot_of_piece.size()) != rig.pieces.size() || mesh_transforms.size() != slot_of_piece.size()) return false;
	touch_rigs();
	rig.calm = false;
	leave_batches(rig);
	free_skin(rig);
	rig.cover_hid = false;                 // (the caller shows or hides its nodes now)
	int slots = 0;
	for (size_t i = 0; i < rig.pieces.size(); ++i) {
		rig.pieces[i].batch = -1;
		rig.pieces[i].slot = slot_of_piece[int64_t(i)];
		rig.pieces[i].mesh_rel = mesh_transforms[int64_t(i)];
		slots = std::max(slots, rig.pieces[i].slot + 1);
	}
	for (int64_t i = 0; i < skins.size(); ++i) {
		const int skin = skins[i];
		if (skin < 0) return false;
		if (size_t(skin) >= rig_skins_.size()) rig_skins_.resize(size_t(skin) + 1);
		rig_skins_[size_t(skin)].dirty = true;
		rig.skins.push_back(skin);
	}
	const int size = 1 + slots * 3;
	std::vector<int>& spare = skin_free_[size];
	if (!spare.empty()) {
		rig.block = spare.back();
		spare.pop_back();
	} else {
		rig.block = skin_used_;
		skin_used_ += size;
		int rows = 16;
		while (rows * SKIN_TEXTURE_WIDTH < skin_used_) rows *= 2;
		skin_texels_.resize(size_t(rows) * SKIN_TEXTURE_WIDTH * 4, 0.0f);
	}
	rig.slots = slots;
	rig.look[0] = color.r;
	rig.look[1] = color.g;
	rig.look[2] = color.b;
	rig.look[3] = float(damage);
	rig.root_rel = root;
	rig.skinned = true;
	rig.batched = true;
	rig.stale = true;
	return true;
}

bool BarSimNative::set_unit_shadow(int64_t unit_id, Object* decal, double reach) {
	ahead_.Settle();
	auto it = rigs_.find(int(unit_id));
	if (it == rigs_.end()) return false;
	it->second.shadow = decal != nullptr ? uint64_t(decal->get_instance_id()) : 0;
	it->second.shadow_reach = float(reach);
	it->second.shadow_on_ground = false;       // the next sample decides
	it->second.calm = false;
	touch_rigs();
	return true;
}

PackedFloat32Array BarSimNative::unit_shadows() const {
	int64_t count = 0;
	for (const auto& entry : rigs_) count += entry.second.shadow_on_ground && entry.second.shown;
	PackedFloat32Array buffer;
	buffer.resize(count * 16);
	float* out = buffer.ptrw();
	for (const auto& entry : rigs_) {
		const UnitRig& rig = entry.second;
		if (!rig.shadow_on_ground || !rig.shown) continue;
		const Vector3 at = rig.pos_from.lerp(rig.pos_to, rig.body_applied < 0.0f ? 1.0f : rig.body_applied);
		const float row[16] = {rig.shadow_reach * 2.0f, 0, 0, at.x, 0, 36.0f, 0, at.y, 0, 0, rig.shadow_reach * 2.0f, at.z, rig.slope_x, rig.slope_z, rig.shadow_reach, 0};
		out = std::copy(row, row + 16, out);
	}
	return buffer;
}

PackedFloat32Array BarSimNative::take_unit_shadows() {
	if (shadows_taken_ == rig_touches_) return PackedFloat32Array();
	shadows_taken_ = rig_touches_;
	PackedFloat32Array rows = unit_shadows();
	shadows_kept_ = rows;
	if (rows.is_empty()) rows.push_back(0.0f);
	return rows;
}

PackedFloat32Array BarSimNative::box_rows(const Array& nodes, const PackedVector3Array& sizes) const {
	PackedFloat32Array buffer;
	buffer.resize(std::min(nodes.size(), sizes.size()) * 12);
	float* out = buffer.ptrw();
	int64_t count = 0;
	for (int64_t i = 0; i < std::min(nodes.size(), sizes.size()); ++i) {
		const Node3D* node = Object::cast_to<Node3D>(static_cast<Object*>(nodes[i]));
		if (node == nullptr || !node->is_visible() || !node->is_inside_tree()) continue;
		const Vector3 at = node->get_global_position(), size = sizes[i];
		const float row[12] = {float(size.x), 0, 0, float(at.x), 0, float(size.y), 0, float(at.y), 0, 0, float(size.z), float(at.z)};
		std::copy(row, row + 12, out + count * 12);
		++count;
	}
	buffer.resize(count * 12);
	return buffer;
}

PackedFloat32Array BarSimNative::mark_rows(const Array& nodes, const PackedFloat32Array& custom, int64_t room) const {
	PackedFloat32Array buffer;
	if (room <= 0) return buffer;
	buffer.resize(room * 16);
	float* out = buffer.ptrw();
	const float* extra = custom.ptr();
	const int64_t count = std::min({room, int64_t(nodes.size()), int64_t(custom.size() / 4)});
	std::fill(out, out + room * 16, 0.0f);
	for (int64_t i = 0; i < count; ++i, out += 16, extra += 4) {
		const Node3D* node = Object::cast_to<Node3D>(static_cast<Object*>(nodes[i]));
		if (node == nullptr || !node->is_inside_tree()) continue;
		const Vector3 at = node->get_global_position();
		out[0] = out[5] = out[10] = 1.0f;
		out[3] = float(at.x);
		out[7] = float(at.y);
		out[11] = float(at.z);
		std::copy(extra, extra + 4, out + 12);
	}
	return buffer;
}

double BarSimNative::ray_ground(const PackedFloat32Array& heights, int64_t width, int64_t depth, const Vector4& bounds, const Vector3& origin, const Vector3& ray, double near_t, double far_t, double step) {
	if (width < 2 || depth < 2 || heights.size() < width * depth || step <= 0.0) return -3.0;
	const float* h = heights.ptr();
	const double min_x = bounds.x, min_z = bounds.y, wide = std::max(double(bounds.z) - min_x, 0.001), deep = std::max(double(bounds.w) - min_z, 0.001);
	// (as command_map_loader.gd _height_at_world_xz: two triangles a square, CGround::InterpolateCornerHeight)
	const auto above = [&](double t) {
		const Vector3 p = origin + ray * real_t(t);
		const double fx = std::clamp((double(p.x) - min_x) / wide, 0.0, 1.0) * double(width - 1), fz = std::clamp((double(p.z) - min_z) / deep, 0.0, 1.0) * double(depth - 1);
		const int64_t x0 = std::clamp<int64_t>(int64_t(std::floor(fx)), 0, width - 1), z0 = std::clamp<int64_t>(int64_t(std::floor(fz)), 0, depth - 1);
		const int64_t x1 = std::min(x0 + 1, width - 1), z1 = std::min(z0 + 1, depth - 1);
		const double tx = fx - double(x0), tz = fz - double(z0);
		const double h00 = h[z0 * width + x0], h10 = h[z0 * width + x1], h01 = h[z1 * width + x0], h11 = h[z1 * width + x1];
		return double(p.y) - (tx + tz < 1.0 ? h00 + tx * (h10 - h00) + tz * (h01 - h00) : h11 + (1.0 - tx) * (h01 - h11) + (1.0 - tz) * (h10 - h11));
	};
	double before = near_t;
	const double first = above(near_t);
	if (!std::isfinite(first) || first < -0.001) return -1.0;
	if (std::fabs(first) <= 0.001) return near_t;
	const int64_t steps = int64_t(std::ceil((far_t - near_t) / step));
	for (int64_t i = 1; i <= steps; ++i) {
		double t = std::min(near_t + double(i) * step, far_t);
		const double delta = above(t);
		if (!std::isfinite(delta)) return -3.0;
		if (delta <= 0.0) {
			for (int n = 0; n < 18; ++n) {
				const double middle = (before + t) * 0.5;
				if (above(middle) > 0.0) before = middle;
				else t = middle;
			}
			return (before + t) * 0.5;
		}
		before = t;
	}
	return -2.0;
}

PackedInt32Array BarSimNative::unit_nodes_near(double x, double z, double reach) const {
	PackedInt32Array found;
	found.push_back(0);
	int32_t nodes = 0;
	for (const auto& entry : rigs_) {
		const UnitRig& rig = entry.second;
		if (rig.node == 0) continue;
		++nodes;
		// (what is far from where it was and is going is not near in between)
		const double margin = reach + 64.0 + std::abs(rig.pos_to.x - rig.pos_from.x) + std::abs(rig.pos_to.z - rig.pos_from.z);
		if (rig.body_known && !rig.body_moving && (std::abs(rig.pos_to.x - x) > margin || std::abs(rig.pos_to.z - z) > margin)) continue;
		const Node3D* node = Object::cast_to<Node3D>(ObjectDB::get_instance(rig.node));
		if (node == nullptr) continue;
		const Vector3 at = node->get_position();
		if (Vector2(float(at.x - x), float(at.z - z)).length() < reach) found.push_back(entry.first);
	}
	found.set(0, nodes);
	return found;
}

// Preserve the script's lexicographic [distance, x, z, radius] tie breaks.
// Only the nearest entries fit in the grass shader's uniform array.
PackedVector3Array BarSimNative::grass_feet(const Array& ids, const Dictionary& units, const Vector3& camera, int64_t limit) const {
	if (limit <= 0 || ids.is_empty()) return {};
	const String air("is_air"), node("node"), radius("radius");
	std::vector<std::array<double, 4>> feet;
	feet.reserve(size_t(ids.size()));
	for (int64_t i = 0; i < ids.size(); ++i) {
		const Variant value = units.get(ids[i], Variant());
		if (value.get_type() != Variant::DICTIONARY) continue;
		const Dictionary entry = value;
		if (bool(entry.get(air, false))) continue;
		const Node3D* body = Object::cast_to<Node3D>(entry.get(node, Variant()).get_validated_object());
		if (body == nullptr) continue;
		const Vector3 at = body->get_position();
		const double away = Vector2(at.x - camera.x, at.z - camera.z).length();
		if (away < 1100.0) {
			const double reach = std::clamp(double(entry.get(radius, 22.0)) * 1.1, 12.0, 90.0);
			feet.push_back({away, at.x, at.z, reach});
		}
	}
	const int64_t count = std::min(limit, int64_t(feet.size()));
	std::partial_sort(feet.begin(), feet.begin() + count, feet.end());
	PackedVector3Array out;
	out.resize(count);
	for (int64_t i = 0; i < count; ++i) {
		const auto& foot = feet[size_t(i)];
		out.set(i, Vector3(foot[1], foot[2], foot[3]));
	}
	return out;
}

// Who raises dust (command_motion_dust_v1.gd): every unit is looked at once in `every`
// frames (its id's turn). [looked at, moving, then four a unit that moves between `slow`
// and `fast` elmos a frame within `near` of the camera: id, how far it went (x, z), speed].
PackedFloat32Array BarSimNative::unit_movers(int64_t frame, int64_t every, double slow, double fast, double near, const Vector3& camera) {
	PackedFloat32Array found;
	int looked = 0, moving = 0;
	found.push_back(0.0f);
	found.push_back(0.0f);
	const int step = int(std::max<int64_t>(every, 1)), turn = int(frame % step);
	for (auto& entry : rigs_) {
		if (entry.first % step != turn) continue;
		UnitRig& rig = entry.second;
		if (rig.node == 0 || rig.ghost) continue;
		const Node3D* node = Object::cast_to<Node3D>(ObjectDB::get_instance(rig.node));
		if (node == nullptr) continue;
		++looked;
		const Vector3 at = node->get_position();
		const int passed = int(frame) - rig.dust_frame;
		const Vector3 moved = at - rig.dust_at;
		rig.dust_frame = int(frame);
		rig.dust_at = at;
		if (passed <= 0 || passed > step * 3) continue;
		const double speed = Vector2(moved.x, moved.z).length() / double(passed);
		if (speed < slow || speed > fast) continue;
		++moving;
		if (at.distance_squared_to(camera) > near * near) continue;
		found.push_back(float(entry.first));
		found.push_back(moved.x);
		found.push_back(moved.z);
		found.push_back(float(speed));
	}
	found.set(0, float(looked));
	found.set(1, float(moving));
	return found;
}

PackedInt32Array BarSimNative::unit_nodes_by_ray(const Vector3& from, const Vector3& way, double spread, double margin) const {
	PackedInt32Array found;
	found.push_back(0);
	int32_t nodes = 0;
	for (const auto& entry : rigs_) {
		const UnitRig& rig = entry.second;
		if (rig.node == 0) continue;
		++nodes;
		const Vector3 away = rig.pos_to - from;
		const double along = std::max(double(away.dot(way)), 0.0);
		const double beside = (away - way * real_t(along)).length();
		if (!rig.body_known || beside <= along * spread + margin + rig.pos_to.distance_to(rig.pos_from)) found.push_back(entry.first);
	}
	found.set(0, nodes);
	return found;
}

int64_t BarSimNative::unit_skin_block(int64_t unit_id) const {
	auto it = rigs_.find(int(unit_id));
	return it != rigs_.end() ? it->second.block : -1;
}

Dictionary BarSimNative::take_unit_skins() {
	Dictionary result;
	result["rows"] = int64_t(skin_texels_.size() / (SKIN_TEXTURE_WIDTH * 4));
	PackedByteArray data;
	if (skin_moved_) {
		data.resize(int64_t(skin_texels_.size() * sizeof(float)));
		std::memcpy(data.ptrw(), skin_texels_.data(), skin_texels_.size() * sizeof(float));
		skin_moved_ = false;
	}
	result["data"] = data;
	Array skins;
	bool any = false;
	for (const RigSkin& skin : rig_skins_) any = any || skin.dirty;
	if (any) {
		std::vector<std::vector<std::pair<int, int>>> members(rig_skins_.size());
		std::vector<char> ghosting(rig_skins_.size(), 0);
		for (const auto& entry : rigs_) {
			const UnitRig& rig = entry.second;
			if (!rig.skinned || !rig.drawn) continue;
			for (int skin : rig.skins)
				if (rig_skins_[size_t(skin)].dirty) {
					members[size_t(skin)].emplace_back(rig.block, rig.cover);
					ghosting[size_t(skin)] = ghosting[size_t(skin)] || rig.ghost;
				}
		}
		for (size_t index = 0; index < rig_skins_.size(); ++index) {
			RigSkin& skin = rig_skins_[index];
			if (!skin.dirty) continue;
			skin.dirty = false;
			const std::vector<std::pair<int, int>>& blocks = members[index];
			skin.blocks.clear();
			for (const std::pair<int, int>& block : blocks) skin.blocks.push_back(block.first);
			if (blocks.empty() && !skin.filled) continue;
			skin.filled = !blocks.empty();
			int64_t capacity = 4;
			while (capacity < int64_t(blocks.size())) capacity *= 2;
			PackedFloat32Array buffer;
			buffer.resize(capacity * 16);
			float* out = buffer.ptrw();
			std::fill(out, out + capacity * 16, 0.0f);
			bool fading = false;
			for (size_t i = 0; i < blocks.size(); ++i) {
				float* row = out + i * 16;
				row[0] = row[5] = row[10] = 1.0f;
				row[12] = float(blocks[i].first);
				row[15] = float(blocks[i].second) / 16.0f;
				fading = fading || blocks[i].second > 0;
			}
			Array row;
			row.push_back(int64_t(index));
			row.push_back(int64_t(blocks.size()));
			row.push_back(buffer);
			row.push_back(fading);
			row.push_back(bool(ghosting[index]));   // (a unit that has gone dissolves in it: ANIM-1)
			skins.push_back(row);
		}
	}
	result["skins"] = skins;
	if (bounds_taken_ == rig_touches_) {   // (nothing has moved since)
		result["bounds"] = Array();
		return result;
	}
	bounds_taken_ = rig_touches_;
	// where each skin's units are, for those it changed for: what the renderer
	// culls, and chooses a level of detail, by
	constexpr float BOUNDS_STEP = 64.0f;
	struct Bounds { float low[3], high[3]; bool any = false; };
	std::vector<Bounds> bounds(rig_skins_.size());
	for (const auto& entry : rigs_) {
		const UnitRig& rig = entry.second;
		if (!rig.skinned || !rig.drawn) continue;
		for (int skin : rig.skins) {
			Bounds& b = bounds[size_t(skin)];
			for (int axis = 0; axis < 3; ++axis) {
				const float from = std::min(rig.pos_from[axis], rig.pos_to[axis]), to = std::max(rig.pos_from[axis], rig.pos_to[axis]);
				b.low[axis] = b.any ? std::min(b.low[axis], from) : from;
				b.high[axis] = b.any ? std::max(b.high[axis], to) : to;
			}
			b.any = true;
		}
	}
	Array moved;
	for (size_t index = 0; index < rig_skins_.size(); ++index) {
		if (!bounds[index].any) continue;
		RigSkin& skin = rig_skins_[index];
		bool changed = false;
		for (int axis = 0; axis < 3; ++axis) {
			const float low = std::floor(bounds[index].low[axis] / BOUNDS_STEP) * BOUNDS_STEP, high = std::ceil(bounds[index].high[axis] / BOUNDS_STEP) * BOUNDS_STEP;
			changed = changed || low != skin.low[axis] || high != skin.high[axis];
			skin.low[axis] = low;
			skin.high[axis] = high;
		}
		if (!changed) continue;
		Array row;
		row.push_back(int64_t(index));
		row.push_back(AABB(Vector3(skin.low[0], skin.low[1], skin.low[2]), Vector3(skin.high[0] - skin.low[0], skin.high[1] - skin.low[1], skin.high[2] - skin.low[2])));
		moved.push_back(row);
	}
	result["bounds"] = moved;
	return result;
}

int64_t BarSimNative::put_ray_pieces(const Array& rows, bool all) {
	if (rays_taken_ == int64_t(rig_touches_) && !all) return 0;   // (nothing has moved since)
	rays_taken_ = int64_t(rig_touches_);
	RenderingServer* server = RenderingServer::get_singleton();
	int64_t put = 0;
	for (int64_t i = 0; i < rows.size(); ++i) {
		const Array row = rows[i];
		const int64_t skin = row[0];
		const PackedInt32Array slots = row[3];
		if (skin < 0 || size_t(skin) >= rig_skins_.size()) continue;
		const std::vector<int>& blocks = rig_skins_[size_t(skin)].blocks;
		PackedFloat32Array transforms;
		transforms.resize(slots.size() * int64_t(blocks.size()) * 12);
		float* out = transforms.ptrw();
		for (int64_t s = 0; s < slots.size(); ++s)
			for (int block : blocks) {
				const size_t at = size_t(block) * 4 + 4 + size_t(slots[s]) * 12;
				if (at + 12 <= skin_texels_.size()) {
					std::copy_n(skin_texels_.data() + at, 12, out);
				} else {
					std::fill_n(out, 12, 0.0f);
				}
				out += 12;
			}
		put += transforms.size() / 12;
		// (by name: only our Godot has it)
		server->call("multimesh_set_ray_pieces", row[1], row[2], transforms);
	}
	return put;
}

bool BarSimNative::set_unit_batches(int64_t unit_id, const PackedInt32Array& batch_of_piece, const Array& mesh_transforms, const Transform3D& root) {
	auto it = rigs_.find(int(unit_id));
	if (it == rigs_.end()) return false;
	UnitRig& rig = it->second;
	touch_rigs();
	rig.calm = false;
	leave_batches(rig);
	free_skin(rig);
	rig.cover_hid = false;
	if (batch_of_piece.is_empty()) {
		// back to the nodes: all of them are written again
		rig.batched = false;
		rig.moving = true;
		rig.body_moving = true;
		for (RigPiece& piece : rig.pieces) {
			piece.batch = -1;
			piece.slot = -1;
			piece.ever = false;
			piece.applied = -1.0f;
			piece.due = true;
		}
		rig.tilt_written = rig.tilted;         // brought up to date with the body
		rig.body_applied = -1.0f;
		return true;
	}
	if (size_t(batch_of_piece.size()) != rig.pieces.size() || mesh_transforms.size() != batch_of_piece.size()) return false;
	for (size_t i = 0; i < rig.pieces.size(); ++i) {
		const int batch = batch_of_piece[int64_t(i)];
		rig.pieces[i].batch = batch;
		rig.pieces[i].mesh_rel = mesh_transforms[int64_t(i)];
		if (batch >= 0 && size_t(batch) >= rig_batches_.size()) rig_batches_.resize(size_t(batch) + 1);
	}
	rig.root_rel = root;
	rig.batched = true;
	rig.stale = true;
	leave_batches(rig);
	return true;
}

void BarSimNative::unbind_unit_rig(int64_t unit_id) {
	ahead_.Settle();                      // (the step's thread reads the rigs)
	auto it = rigs_.find(int(unit_id));
	if (it == rigs_.end()) return;
	touch_rigs();
	UnitRig& rig = it->second;
	if (rig_anim_.wrecks && sim_ && rig.skinned && rig.drawn && rig.body_known && !rig.ghost) {
		// a unit that has died (not one gone out of sight) dissolves where it was last
		// drawn (ghost_rig): kept under a number no unit has
		const barsim::Unit* u = sim_->GetUnit(int(unit_id));
		const bool gone = u == nullptr || u->isDead || size_t(unit_id) >= unit_generations_.size() || unit_generations_[size_t(unit_id)] != rig.generation;
		if (gone) {
			UnitRig ghost = std::move(rig);
			rigs_.erase(it);
			relist(int(unit_id));
			ghost.ghost = true;
			ghost.ghost_frame = sim_->Frame();
			ghost.node = ghost.root = ghost.shadow = 0;
			ghost.shadow_reach = 0.0f;
			ghost.shadow_on_ground = false;
			ghost.pos_from = ghost.pos_to;      // (it stays as it was last drawn)
			ghost.yaw_from = ghost.yaw_to;
			ghost.turn_from = ghost.turn_to;
			ghost.roll_from = ghost.roll_to;
			ghost.turn_from_sum = ghost.turn_to_sum;
			ghost.body_moving = false;
			ghost.body_applied = 1.0f;
			ghost.moving = false;
			ghost.swaying = false;
			for (RigPiece& piece : ghost.pieces) {
				piece.from = piece.to = piece.written;
				piece.due = false;
			}
			ghost.stale = true;
			ghost.calm = false;
			++rig_ghosts_made_;
			const int ghost_id = -2 - int(rig_ghost_serial_++ % 1000000);
			rigs_[ghost_id] = std::move(ghost);
			relist(ghost_id);
			return;
		}
	}
	leave_batches(rig);
	free_skin(rig);
	rigs_.erase(it);
	relist(int(unit_id));
}

void BarSimNative::clear_unit_rigs() {
	ahead_.Settle();                      // (the step's thread reads the rigs)
	touch_rigs();
	rigs_.clear();
	rigs_changed_ = true;
	rig_skins_.clear();
	skin_texels_.clear();
	skin_free_.clear();
	skin_used_ = 0;
	skin_moved_ = false;
	for (RigBatch& batch : rig_batches_) batch.dirty = true;
}

void BarSimNative::set_rig_detail(const Dictionary& detail) {
	const RigDetail before = rig_detail_;
	rig_detail_.camera = detail.get("camera", Vector3());
	rig_detail_.pixels = float(double(detail.get("pixels", 0.0)));
	rig_detail_.icons = float(double(detail.get("icons", 0.0)));
	rig_detail_.from = float(double(detail.get("from", 0.5)));
	rig_detail_.to = std::max(float(double(detail.get("to", 1.0))), rig_detail_.from + 0.01f);
	rig_detail_.ratio = float(double(detail.get("ratio", 1.0)));
	const PackedFloat32Array rates = detail.get("rates", PackedFloat32Array());
	rig_detail_.rates.assign(rates.ptr(), rates.ptr() + rates.size() / 2 * 2);
	const RigDetail& d = rig_detail_;
	if (d.camera != before.camera || d.pixels != before.pixels || d.icons != before.icons || d.from != before.from || d.to != before.to || d.ratio != before.ratio || d.rates != before.rates) ++rig_view_;
}

void BarSimNative::set_rig_motion(const Dictionary& motion) {
	RigMotion& m = rig_motion_;
	m.on = bool(motion.get("on", false));
	m.sway = float(double(motion.get("sway", 0.004)));
	m.most = float(double(motion.get("most", 0.08)));
	m.kick = float(double(motion.get("kick", 0.6)));
	m.kick_tilt = float(double(motion.get("kick_tilt", 0.03)));
	m.omega = std::max(float(double(motion.get("omega", 7.0))), 0.5f);
	m.kick_omega = std::max(float(double(motion.get("kick_omega", 14.0))), 0.5f);
	m.damping = std::clamp(float(double(motion.get("damping", 1.0))), 0.1f, 1.0f);
	const bool was_life = m.life, was_walk = m.walk;
	m.life = bool(motion.get("life", true));
	m.walk = bool(motion.get("walk", true));
	touch_rigs();
	if (m.life != was_life || m.walk != was_walk)
		for (auto& entry : rigs_) entry.second.stale = true;   // (drawn anew, with it or without)
}

void BarSimNative::set_rig_animation(const Dictionary& animation) {
	ahead_.Settle();
	RigAnimation& m = rig_anim_;
	const RigAnimation before = m;
	m.tracks = bool(animation.get("tracks", false));
	m.feet = bool(animation.get("feet", false));
	m.wrecks = bool(animation.get("wrecks", false));
	m.waves = bool(animation.get("waves", false));
	m.idle = bool(animation.get("idle", false));
	m.wreck_frames = std::clamp(int(int64_t(animation.get("wreck_frames", int64_t(18)))), 2, 120);
	if (m.tracks == before.tracks && m.feet == before.feet && m.wrecks == before.wrecks && m.waves == before.waves && m.idle == before.idle && m.wreck_frames == before.wreck_frames) return;
	touch_rigs();
	for (auto& entry : rigs_) {
		UnitRig& rig = entry.second;
		rig.stale = true;                  // (drawn anew: as before where it is off)
		rig.calm = false;
		if (!m.feet) rig.grid_known = false;
		if (!m.idle) rig.idle_level = rig.glance_level = 0;
	}
}

Dictionary BarSimNative::rig_animation_stats() const {
	Dictionary result;
	result["tracks"] = rig_anim_.tracks;
	result["feet"] = rig_anim_.feet;
	result["wrecks"] = rig_anim_.wrecks;
	result["waves"] = rig_anim_.waves;
	result["idle"] = rig_anim_.idle;
	int64_t legged = 0, ghosts = 0, turning = 0;
	for (const auto& entry : rigs_) {
		const UnitRig& rig = entry.second;
		legged += !rig.legs.empty() && !rig.ghost;
		ghosts += rig.ghost;
		turning += rig_anim_.tracks && rig.skinned && !rig.ghost && rig.turn_to_sum != rig.turn_from_sum;
	}
	result["turning"] = turning;            // (of the last sample: skinned units whose sides roll apart)
	int64_t ships = 0, hovers = 0, air = 0, idling = 0, glancing = 0, glancers = 0;
	for (const auto& entry : rigs_) {
		const UnitRig& rig = entry.second;
		ships += rig.bob == BobShip;
		hovers += rig.bob == BobHoverWater || rig.bob == BobHoverLand;
		air += rig.bob == BobAir;
		idling += rig.idle != IdleNone && rig.idle_level > 0;
		glancing += rig.idle != IdleNone && rig.glance_level > 0;
		glancers += rig.glance_piece >= 0;
	}
	result["glancing"] = glancing;          // (of the last sample: looking around, FX-16)
	PackedInt32Array looking, waiting;
	for (const auto& entry : rigs_) {
		if (entry.second.glance_piece < 0 || entry.second.idle == IdleNone) continue;
		(entry.second.glance_level > 0 ? looking : waiting).push_back(entry.first);
	}
	result["glancing_ids"] = looking;       // (who looks about, and who has a piece to but does not now)
	result["glance_waiting_ids"] = waiting;
	result["glancers"] = glancers;          // (rigs with a piece to look around with)
	result["glancing_drawn"] = int64_t(rig_glancing_.load());   // (of the last drawn frame)
	result["walking_drawn"] = int64_t(rig_walking_.load());     // (FX-17: walkers swaying with their stride, last drawn frame)
	int64_t parked = 0, factories = 0, rotors = 0;
	for (const auto& entry : rigs_) {
		parked += entry.second.idle == IdleAircraft && entry.second.idle_level > 0;
		factories += entry.second.idle == IdleFactory && entry.second.glance_level > 0;
		rotors += entry.second.idle == IdleAircraft && entry.second.rotor_piece >= 0 && entry.second.rotor_axis >= 0 && entry.second.idle_level > 0;
	}
	result["parked_aircraft"] = parked;     // (of the last sample)
	result["factories_looking"] = factories;
	result["rotors_turning"] = rotors;
	Dictionary axes;
	for (const auto& entry : rigs_)
		if (entry.second.rotor_piece >= 0) axes[entry.first] = int64_t(entry.second.rotor_axis);
	result["rotor_axes"] = axes;            // (the axis each rotor turns about, -1 not known yet)
	result["riding_ships"] = ships;         // (of the last sample)
	result["riding_hovers"] = hovers;
	result["idling"] = idling;
	result["riding_air"] = air;
	result["riding_drawn"] = int64_t(rig_bobbing_.load());   // (of the last drawn frame)
	result["legged"] = legged;
	result["feet_placed"] = int64_t(rig_feet_placed_.load());
	result["ghosts"] = ghosts;
	result["ghosts_made"] = rig_ghosts_made_;
	return result;
}

namespace {

std::string lower_name(const std::string& name) {
	std::string result = name;
	for (char& c : result) c = char(std::tolower(static_cast<unsigned char>(c)));
	return result;
}

bool has_any(const std::string& name, std::initializer_list<const char*> parts) {
	for (const char* part : parts)
		if (name.find(part) != std::string::npos) return true;
	return false;
}

// A link of a leg by its name (the BAR models' own: pelvis > l/r thigh > knee > leg >
// foot, base > legNa > legNb > legNc, base > flthigh > flleg > flfoot); armour plates,
// aim points, toes and fingers ride on a leg without being one of its links.
bool leg_link(const std::string& name) {
	return has_any(name, {"thigh", "knee", "leg", "shin", "foot", "hip", "calf", "ankle"}) && !has_any(name, {"armor", "armour", "aim", "toe", "finger", "fire", "flare", "gun"});
}

}  // namespace

// What a model looks around with (FX-16): the piece its script turns to aim, by the
// names BAR's models give it (aimy1, else turret, else torso, else a constructor's
// upper or lower turret), never the root; and a head under it, if it has one.
void BarSimNative::find_glance(UnitRig& rig, const barsim::ModelDef* def) const {
	rig.glance_piece = rig.glance_head = rig.rotor_piece = -1;
	for (int& more : rig.glance_more) more = -1;
	if (def == nullptr || def->pieces.size() != rig.pieces.size() || def->pieces.size() < 2) return;
	const std::vector<barsim::ModelPieceDef>& pieces = def->pieces;
	// (FX-17: an aircraft's rotor or fan, turned over slowly while it is parked)
	for (size_t i = 1; i < pieces.size() && rig.rotor_piece < 0; ++i)
		if (has_any(lower_name(pieces[i].name), {"rotor", "fan", "blade", "prop"}) && !has_any(lower_name(pieces[i].name), {"fanbase", "flare"})) rig.rotor_piece = int(i);
	// (the axis it spins about: a disc is thinnest along it; the script's own turn in the air
	// corrects it, sample_rig)
	if (rig.rotor_piece >= 0 && rig.rotor_axis < 0) {
		const barsim::ModelPieceDef& rotor = pieces[size_t(rig.rotor_piece)];
		const float size[3] = {rotor.maxs.x - rotor.mins.x, rotor.maxs.y - rotor.mins.y, rotor.maxs.z - rotor.mins.z};
		const int thin = size[0] <= size[1] && size[0] <= size[2] ? 0 : (size[1] <= size[2] ? 1 : 2);
		const float rest = std::min(size[(thin + 1) % 3], size[(thin + 2) % 3]);
		if (size[thin] > 0.0f && size[thin] < 0.5f * rest) rig.rotor_axis = int8_t(thin);
	}
	// (FX-17: a nano tower's aim; a factory's nano heads, each its own)
	for (const char* want : {"aimy1", "turret", "torso", "upturret", "loturret", "aim", "head1", "turret1"}) {
		for (size_t i = 1; i < pieces.size() && rig.glance_piece < 0; ++i)
			if (lower_name(pieces[i].name) == want) rig.glance_piece = int(i);
		if (rig.glance_piece >= 0) break;
	}
	if (rig.glance_piece < 0) {
		// (a factory with one nano head)
		for (size_t i = 1; i < pieces.size() && rig.glance_piece < 0; ++i)
			if (lower_name(pieces[i].name) == "head" && pieces[i].parent == 0) rig.glance_piece = int(i);
		return;
	}
	const std::string first = lower_name(pieces[size_t(rig.glance_piece)].name);
	if (first == "head1" || first == "turret1") {
		const std::string stem = first.substr(0, first.size() - 1);
		int k = 0;
		for (size_t i = 1; i < pieces.size() && k < 3; ++i)
			for (int n = 2; n <= 4; ++n)
				if (lower_name(pieces[i].name) == stem + char('0' + n)) rig.glance_more[k++] = int(i);
		return;
	}
	for (size_t i = 1; i < pieces.size(); ++i) {
		if (int(i) == rig.glance_piece || lower_name(pieces[i].name) != "head") continue;
		int at = pieces[i].parent;
		for (int hops = 0; at >= 0 && at != rig.glance_piece && hops < 16; ++hops) at = pieces[size_t(at)].parent;
		if (at == rig.glance_piece) {
			rig.glance_head = int(i);
			break;
		}
	}
}

// The legs of a model (ANIM-1, "feet"): from each piece the root carries that is a
// leg's link, down through the links below it; the deepest is its foot. Two legs or
// more of two links or more, or none.
void BarSimNative::find_legs(UnitRig& rig, const barsim::ModelDef* def) const {
	rig.legs.clear();
	rig.biped = false;
	rig.track_half = 0.0f;
	if (def == nullptr || def->pieces.size() != rig.pieces.size() || def->pieces.empty()) return;
	const std::vector<barsim::ModelPieceDef>& pieces = def->pieces;
	// (how far its tracks are from its middle: its track pieces, else its widest third)
	float tracks = 0.0f;
	int track_pieces = 0;
	for (const barsim::ModelPieceDef& piece : pieces) {
		const std::string name = lower_name(piece.name);
		if (name.find("track") != std::string::npos && std::fabs(piece.offset.x) > 1.0f) {
			tracks += std::fabs(piece.offset.x);
			++track_pieces;
		}
	}
	if (track_pieces > 0) {
		rig.track_half = tracks / float(track_pieces);
	} else if (pieces[0].maxs.x > pieces[0].mins.x) {
		rig.track_half = std::max(std::fabs(pieces[0].mins.x), std::fabs(pieces[0].maxs.x)) * 0.7f;
	}
	bool biped = false;
	for (int child : pieces[0].children) {
		if (child < 0 || size_t(child) >= pieces.size() || !leg_link(lower_name(pieces[size_t(child)].name))) continue;
		UnitRig::Leg leg;
		int at = child;
		while (at >= 0) {
			leg.chain.push_back(at);
			const std::string name = lower_name(pieces[size_t(at)].name);
			biped = biped || has_any(name, {"thigh", "knee", "shin", "foot", "hip", "calf", "ankle"});
			int next = -1;
			for (int below : pieces[size_t(at)].children)
				if (below >= 0 && size_t(below) < pieces.size() && leg_link(lower_name(pieces[size_t(below)].name))) { next = below; break; }
			at = next;
			if (leg.chain.size() >= 6) break;
		}
		if (leg.chain.size() < 2) continue;
		bool foot = false;
		for (int link : leg.chain) foot = foot || lower_name(pieces[size_t(link)].name).find("foot") != std::string::npos;
		if (!foot) {
			// (a spider's last link touches with its tip: the corner of its box farthest
			// from where it turns)
			const barsim::ModelPieceDef& last = pieces[size_t(leg.chain.back())];
			if (last.maxs.x < last.mins.x) continue;
			leg.tip = true;
			float farthest = -1.0f;
			for (int corner = 0; corner < 8; ++corner) {
				const Vector3 c((corner & 1) ? last.maxs.x : last.mins.x, (corner & 2) ? last.maxs.y : last.mins.y, (corner & 4) ? last.maxs.z : last.mins.z);
				if (c.length_squared() > farthest) {
					farthest = c.length_squared();
					leg.tip_at = c;
				}
			}
		}
		// what each joint carries: itself and everything below it
		const size_t joints = leg.tip ? leg.chain.size() : leg.chain.size() - 1;
		for (size_t k = 0; k < joints; ++k) {
			std::vector<int> carried;
			for (size_t i = 0; i < pieces.size(); ++i) {
				int up = int(i);
				while (up >= 0 && up != leg.chain[k]) up = pieces[size_t(up)].parent;
				if (up == leg.chain[k]) carried.push_back(int(i));
			}
			leg.carried.push_back(std::move(carried));
		}
		rig.legs.push_back(std::move(leg));
	}
	if (rig.legs.size() < 2) rig.legs.clear();
	rig.biped = biped;
}

// The ground under a point near a legged unit: the heights read around it at its last
// sample, between them.
float BarSimNative::ground_of(const UnitRig& rig, float x, float z) const {
	const float u = std::clamp((x - rig.grid_at.x) / rig.grid_step + 1.0f, 0.0f, 2.0f);
	const float v = std::clamp((z - rig.grid_at.z) / rig.grid_step + 1.0f, 0.0f, 2.0f);
	const int i = std::min(int(u), 1), j = std::min(int(v), 1);
	const float fu = u - float(i), fv = v - float(j);
	const float a = rig.grid[j * 3 + i], b = rig.grid[j * 3 + i + 1], c = rig.grid[(j + 1) * 3 + i], d = rig.grid[(j + 1) * 3 + i + 1];
	return (a * (1.0f - fu) + b * fu) * (1.0f - fv) + (c * (1.0f - fu) + d * fu) * fv;
}

// Feet on the ground (ANIM-1): the walk the unit's script plays is for flat ground
// under its middle. Each foot is taken up or down by how far the ground under it is
// from there, the body lowered so that the lowest can reach and leant a little with
// the slope, and each leg bent to its foot about its knee's way (a few turns of each
// joint in turn, from the foot up). Drawn only: the pieces' own poses are left alone.
void BarSimNative::place_feet(UnitRig& rig, const Transform3D& core) {
	const float middle = rig.grid[4];
	const size_t count = rig.legs.size();
	Vector3 flat[8];
	float lift[8];
	float lowest = 0.0f, shortest = 1e9f, most = 0.0f;
	const size_t legs = std::min<size_t>(count, 8);
	const auto contact = [&](const UnitRig::Leg& leg) {
		const Transform3D& foot = rig.pieces[size_t(leg.chain.back())].world;
		return leg.tip ? foot.xform(leg.tip_at) : foot.origin;
	};
	for (size_t l = 0; l < legs; ++l) {
		const UnitRig::Leg& leg = rig.legs[l];
		flat[l] = contact(leg);
		lift[l] = ground_of(rig, flat[l].x, flat[l].z) - middle;
		lowest = std::min(lowest, lift[l]);
		most = std::max(most, std::fabs(lift[l]));
		shortest = std::min(shortest, rig.pieces[size_t(leg.chain.front())].world.origin.distance_to(flat[l]));
	}
	if (most < 0.25f) return;                // (flat enough: as the script has it)
	const float drop = std::max(lowest, -0.4f * shortest);
	// the slope along the unit and across it, from the heights around it
	const float sx = (rig.grid[5] - rig.grid[3]) / (2.0f * rig.grid_step), sz = (rig.grid[7] - rig.grid[1]) / (2.0f * rig.grid_step);
	const Vector3 ahead = core.basis.get_column(2), left = core.basis.get_column(0);
	const float along = sx * ahead.x + sz * ahead.z, across = sx * left.x + sz * left.z;
	const float lean = rig.biped ? 0.3f : 0.6f;
	const Basis tilt = Basis::from_euler(Vector3(-std::atan(along) * lean, 0.0f, std::atan(across) * lean));
	const Transform3D body = Transform3D(Basis(), Vector3(0, drop, 0)) * core * Transform3D(tilt, Vector3()) * rig.root_rel;
	chain_pieces(rig, body);
	const Vector3 up(0, 1, 0);
	for (size_t l = 0; l < legs; ++l) {
		const UnitRig::Leg& leg = rig.legs[l];
		const Vector3 target(flat[l].x, flat[l].y + lift[l], flat[l].z);
		Vector3 c = contact(leg);
		if (c.distance_squared_to(target) < 0.0625f) continue;   // (within a quarter elmo already)
		Vector3 axis;
		if (rig.biped) {
			axis = left.normalized();
		} else {
			Vector3 out = c - body.origin;
			out.y = 0.0f;
			if (out.length_squared() < 1e-4f) continue;
			axis = up.cross(out).normalized();
		}
		float turned[6] = {0, 0, 0, 0, 0, 0};
		for (int pass = 0; pass < 2; ++pass) {
			for (size_t k = leg.carried.size(); k-- > 0;) {
				const Vector3 p = rig.pieces[size_t(leg.chain[k])].world.origin;
				Vector3 u = c - p, v = target - p;
				u -= axis * u.dot(axis);
				v -= axis * v.dot(axis);
				if (u.length_squared() < 1e-4f || v.length_squared() < 1e-4f) continue;
				float angle = std::atan2(axis.dot(u.cross(v)), u.dot(v));
				angle = std::clamp(angle, -0.4f, 0.4f);
				const float total = std::clamp(turned[k] + angle, -0.9f, 0.9f);
				angle = total - turned[k];
				turned[k] = total;
				if (std::fabs(angle) < 1e-5f) continue;
				const Basis r(axis, angle);
				const Transform3D m(r, p - r.xform(p));
				for (int index : leg.carried[k]) rig.pieces[size_t(index)].world = m * rig.pieces[size_t(index)].world;
				c = m.xform(c);
			}
		}
	}
	++rig_feet_placed_;
}

// A rig whose unit has gone (ANIM-1, "wrecks"), at a sample: it fades by simulation
// frames, as much more of its pixels left out each frame (the skins' fading, by its
// cover), while its wreck comes in (command_native_world_view_v1.gd). False once it is gone.
bool BarSimNative::ghost_rig(UnitRig& rig, int frame) {
	const int age = frame - rig.ghost_frame;
	if (!rig_anim_.wrecks || age >= rig_anim_.wreck_frames || age < 0) return false;
	const uint8_t cover = uint8_t(std::clamp(int(std::lround(16.0 * double(age + 1) / double(rig_anim_.wreck_frames + 1))), 1, 15));
	if (cover != rig.cover) {
		rig.cover = cover;
		tell_cover(rig);
	}
	return true;
}

Dictionary BarSimNative::rig_motion_stats() const {
	Dictionary result;
	result["on"] = rig_motion_.on;
	result["swaying"] = int64_t(rig_swaying_.load());
	return result;
}

// After a step (any thread, the rig alone): the springs moved on by the steps that
// passed, by simulation time (so poses never depend on the clock or on threads), then
// drawn to the acceleration in the body's own axes, and a kick back when a weapon
// went off. The turret's way is not known here: the kick goes along the hull.
void BarSimNative::sway_rig(UnitRig& rig, const RigRead& r, int passed, bool blend, bool fired) {
	const RigMotion& m = rig_motion_;
	if (!m.on || !r.sways || rig.node == 0) {
		rig.sway_known = false;
		if (rig.swaying) {                 // (put straight at once, so that off is as before)
			for (int c = 0; c < 3; ++c) rig.sway_x[c] = rig.sway_v[c] = rig.sway_goal[c] = 0.0;
			for (float& p : rig.sway_pose) p = 0.0f;
			rig.swaying = false;
			rig.stale = true;
		}
		return;
	}
	if (rig.swaying && passed > 0)
		for (int c = 0; c < 3; ++c)
			motion_spring_solve(rig.sway_x[c], rig.sway_v[c], rig.sway_goal[c], 0.0, c == 2 ? m.kick_omega : m.omega, double(m.damping), double(passed) / 30.0);
	const Vector3 velocity = r.velocity * 30.0f;          // elmos a second
	if (!blend || passed < 1 || !rig.sway_known) {
		rig.sway_goal[0] = rig.sway_goal[1] = 0.0;
	} else {
		const Vector3 push = (velocity - rig.sway_velocity) * (30.0f / float(passed));
		const Vector3 ahead = r.turn.xform(Vector3(0, 0, 1)), right = r.turn.xform(Vector3(1, 0, 0));
		// speeding up lifts the front (a turn about x by a negative angle), a push to
		// the right leans it to the left (about z, the way it faces, by a positive one)
		rig.sway_goal[0] = std::clamp(-double(push.dot(ahead)) * m.sway, -double(m.most), double(m.most));
		rig.sway_goal[1] = std::clamp(double(push.dot(right)) * m.sway, -double(m.most), double(m.most));
	}
	rig.sway_velocity = velocity;
	rig.sway_known = blend;
	if (fired) {
		// a critically damped spring at rest given the speed v goes v / (omega e) far
		const double e = std::exp(1.0);
		rig.sway_v[2] += m.kick * e * m.kick_omega;
		rig.sway_v[0] -= m.kick_tilt * e * m.omega;
	}
	bool rest = true;
	for (int c = 0; c < 3; ++c)
		if (std::fabs(rig.sway_x[c]) > 0.0001 || std::fabs(rig.sway_v[c]) > 0.001 || rig.sway_goal[c] != 0.0) rest = false;
	if (rest) {
		for (int c = 0; c < 3; ++c) rig.sway_x[c] = rig.sway_v[c] = 0.0;
		if (rig.swaying) rig.stale = true;   // (drawn straight once more)
		for (float& p : rig.sway_pose) p = 0.0f;
	}
	rig.swaying = !rest;
}

// The drawn pose, `a` of a step after the last sample: a function of the sample and
// `a` alone (nothing is kept, so a frame left out loses nothing).
void BarSimNative::pose_sway(UnitRig& rig, float a) {
	const RigMotion& m = rig_motion_;
	for (int c = 0; c < 3; ++c) {
		double x = rig.sway_x[c], v = rig.sway_v[c];
		motion_spring_solve(x, v, rig.sway_goal[c], 0.0, c == 2 ? m.kick_omega : m.omega, double(m.damping), double(std::clamp(a, 0.0f, 1.0f)) / 30.0);
		rig.sway_pose[c] = float(x);
	}
	++rig_swaying_;
}

void BarSimNative::set_unit_extent(int64_t unit_id, double extent) {
	auto it = rigs_.find(int(unit_id));
	if (it == rigs_.end()) return;
	it->second.extent = float(extent);
	it->second.calm = false;
}

bool BarSimNative::set_unit_damage(int64_t unit_id, double damage) {
	auto it = rigs_.find(int(unit_id));
	if (it == rigs_.end() || !it->second.skinned) return false;
	touch_rigs();
	it->second.look[3] = float(damage);
	it->second.stale = true;
	return true;
}

void BarSimNative::set_unit_icons(const PackedInt32Array& unit_ids, const PackedFloat32Array& pixels) {
	if (unit_ids.is_empty() && !rig_icons_) return;
	rig_icons_ = !unit_ids.is_empty();
	for (auto& entry : rigs_) entry.second.icon_next = 0.0f;
	for (int64_t i = 0; i < std::min(unit_ids.size(), pixels.size()); ++i) {
		auto it = rigs_.find(unit_ids[i]);
		if (it != rigs_.end()) it->second.icon_next = pixels[i];
	}
	for (auto& entry : rigs_) {
		UnitRig& rig = entry.second;
		if (rig.icon_px != rig.icon_next) rig.view = 0;       // (looked at again)
		rig.icon_px = rig.icon_next;
	}
}

PackedFloat32Array BarSimNative::place_unit_icons(const PackedInt32Array& unit_ids, const PackedFloat32Array& buffer, int64_t stride, double lift) const {
	PackedFloat32Array result = buffer;
	if (stride < 12 || buffer.size() < unit_ids.size() * stride) return result;
	float* out = result.ptrw();
	for (int64_t i = 0; i < unit_ids.size(); ++i) {
		auto it = rigs_.find(unit_ids[i]);
		if (it == rigs_.end() || !it->second.body_known || it->second.hidden) continue;
		const UnitRig& rig = it->second;
		const Vector3 at = rig.pos_from.lerp(rig.pos_to, rig_alpha_);
		out[i * stride + 3] = float(at.x);
		out[i * stride + 7] = float(at.y + lift);
		out[i * stride + 11] = float(at.z);
	}
	return result;
}

PackedFloat32Array BarSimNative::side_marks(const PackedInt32Array& unit_ids, const PackedFloat32Array& buffer, int64_t stride, const Transform3D& camera, const Projection& lens, const Vector2& screen, double least) {
	PackedFloat32Array result;
	const int64_t rows = unit_ids.size();
	if (stride < 16 || buffer.size() < rows * stride) return result;
	const float* in = buffer.ptr();
	const Transform3D view = camera.affine_inverse();
	constexpr float kLargest = 15.0f, kUnit = 26.0f;   // pixels, elmos: a mark is as wide as its unit, up to this
	struct Seen { int64_t row; float x, y, r; int side, parent; };
	std::vector<Seen> seen;
	seen.reserve(size_t(rows));
	float smallest = kLargest;
	for (int64_t i = 0; i < rows; ++i) {
		const int side = int(std::floor(in[i * stride + 12] * 0.5f + 0.001f));
		if (side < 1 || side > 2) continue;
		const Vector3 eye = view.xform(Vector3(in[i * stride + 3], in[i * stride + 7], in[i * stride + 11]));
		const Vector4 clip = lens.xform(Vector4(eye.x, eye.y, eye.z, 1.0f));
		if (clip.w <= 1.0f) continue;
		const float x = (clip.x / clip.w * 0.5f + 0.5f) * screen.x, y = (0.5f - clip.y / clip.w * 0.5f) * screen.y;
		if (x < -100.0f || y < -100.0f || x > screen.x + 100.0f || y > screen.y + 100.0f) continue;
		const float r = std::clamp(kUnit * std::abs(float(lens.columns[1][1])) * float(screen.y) * 0.5f / float(clip.w), float(least), std::max(kLargest, float(least)));
		smallest = std::min(smallest, r);
		seen.push_back({i, x, y, r, side, int(seen.size())});
	}
	auto root = [&](int at) {
		while (seen[at].parent != at) at = seen[at].parent = seen[seen[at].parent].parent;
		return at;
	};
	auto join = [&](int a, int b) {
		a = root(a); b = root(b);
		if (a != b) seen[std::max(a, b)].parent = std::min(a, b);
	};
	// Those in one small square touch for certain; squares near one another are asked by their first.
	const float cell = std::max(smallest * 1.4f, 1.0f);
	std::unordered_map<int64_t, int> squares;
	squares.reserve(seen.size());
	auto key = [&](int side, int cx, int cy) { return (int64_t(side) << 40) | (int64_t(cx + 1024) << 20) | int64_t(cy + 1024); };
	std::vector<int> firsts;
	for (int i = 0; i < int(seen.size()); ++i) {
		const Seen& one = seen[i];
		auto [it, fresh] = squares.try_emplace(key(one.side, int(std::floor(one.x / cell)), int(std::floor(one.y / cell))), i);
		if (fresh) firsts.push_back(i);
		else join(it->second, i);
	}
	const int reach = int(std::ceil(2.0f * std::max(kLargest, float(least)) * 1.25f / cell));
	for (int i : firsts) {
		const Seen one = seen[i];
		const int cx = int(std::floor(one.x / cell)), cy = int(std::floor(one.y / cell));
		const auto was = marks_with_.find(unit_ids[one.row]);
		for (int dy = 0; dy <= reach; ++dy) for (int dx = dy == 0 ? 1 : -reach; dx <= reach; ++dx) {
			const auto near = squares.find(key(one.side, cx + dx, cy + dy));
			if (near == squares.end()) continue;
			const Seen& other = seen[near->second];
			// (that were one stay one until they are well apart: no flicker between the two)
			const auto other_was = marks_with_.find(unit_ids[other.row]);
			const bool together = was != marks_with_.end() && other_was != marks_with_.end() && was->second == other_was->second;
			const float touch = (one.r + other.r + 1.0f) * (together ? 1.25f : 1.0f);
			if ((one.x - other.x) * (one.x - other.x) + (one.y - other.y) * (one.y - other.y) < touch * touch) join(i, near->second);
		}
	}
	struct Mark { Vector3 at; Vector2 middle; int count = 0; float r = 0.0f, wide = 0.0f; };
	std::vector<Mark> marks;
	std::vector<int> roots;
	// (a few rounds: a ring round several may touch the next one)
	for (int round = 0;; ++round) {
		marks.assign(seen.size(), Mark());
		roots.clear();
		for (int i = 0; i < int(seen.size()); ++i) {
			const Seen& one = seen[i];
			const int to = root(i);
			if (to == i) roots.push_back(i);
			marks[to].at += Vector3(in[one.row * stride + 3], in[one.row * stride + 7], in[one.row * stride + 11]);
			++marks[to].count;
		}
		for (int i : roots) {
			Mark& mark = marks[i];
			mark.at /= real_t(mark.count);
			const Vector3 eye = view.xform(mark.at);
			const Vector4 clip = lens.xform(Vector4(eye.x, eye.y, eye.z, 1.0f));
			const float w = std::max(float(clip.w), 1.0f);
			mark.middle = Vector2((clip.x / w * 0.5f + 0.5f) * screen.x, (0.5f - clip.y / w * 0.5f) * screen.y);
		}
		for (int i = 0; i < int(seen.size()); ++i) {
			Mark& mark = marks[root(i)];
			const float dx = mark.count > 1 ? std::abs(float(mark.middle.x) - seen[i].x) : 0.0f;
			const float dy = mark.count > 1 ? std::abs(float(mark.middle.y) - seen[i].y) : 0.0f;
			mark.r = std::max(mark.r, std::sqrt(dx * dx + dy * dy) + seen[i].r);
			mark.wide = std::max(mark.wide, dx + dy + seen[i].r * 1.2f);
		}
		if (round == 3) break;
		bool joined = false;
		for (int a : roots) {
			if (marks[a].count < 2) continue;
			for (int b : roots) {
				if (a == b || seen[a].side != seen[b].side || (marks[b].count > 1 && b < a)) continue;
				const bool box = seen[a].side == 2;   // (diamonds: how far apart along and across together)
				const float dx = std::abs(float(marks[a].middle.x - marks[b].middle.x)), dy = std::abs(float(marks[a].middle.y - marks[b].middle.y));
				const float apart = box ? dx + dy : std::sqrt(dx * dx + dy * dy);
				const float touch = box ? marks[a].wide + marks[b].wide : marks[a].r + marks[b].r;
				if (apart < touch && root(a) != root(b)) { join(a, b); joined = true; }
			}
		}
		if (!joined) break;
	}
	marks_with_.clear();
	for (int i = 0; i < int(seen.size()); ++i) {
		const int to = root(i);
		if (unit_ids[seen[i].row] >= 0) marks_with_[unit_ids[seen[i].row]] = unit_ids[seen[to].row] >= 0 ? unit_ids[seen[to].row] : -2 - to;
	}
	const int made = int(roots.size());
	result.resize(made * 16);
	float* out = result.ptrw();
	for (int i : roots) {
		const float row[16] = {1, 0, 0, float(marks[i].at.x), 0, 1, 0, float(marks[i].at.y), 0, 0, 1, float(marks[i].at.z), float(seen[i].side), seen[i].side == 2 ? marks[i].wide : marks[i].r, float(marks[i].count), 0};
		std::copy(row, row + 16, out);
		out += 16;
	}
	return result;
}

Dictionary BarSimNative::rig_detail_counts() const {
	int64_t shown = 0, covered = 0, fading = 0;
	for (const auto& entry : rigs_) {
		shown += entry.second.shown;
		covered += entry.second.covered;
		fading += !entry.second.covered && entry.second.cover > 0;
	}
	Dictionary result;
	result["shown"] = shown;
	result["covered"] = covered;
	result["fading"] = fading;
	result["sampled"] = rig_sampled_;
	result["asleep"] = rig_asleep_;          // of the last sample: at rest, left as they are
	result["read_ahead"] = rig_ready_;       // since the start: units the step's thread had read
	result["applies"] = rig_applies_;
	result["shared_usec"] = rig_shared_usec_;   // of apply_unit_rigs: poses on several threads,
	result["nodes_usec"] = rig_nodes_usec_;     // and places put on nodes by the main one
	return result;
}

bool BarSimNative::cover_rig(UnitRig& rig) const {
	if (rig.ghost) return false;           // (its own fading: ghost_rig)
	float amount = 0.0f;
	if (rig_detail_.pixels > 0.0f && rig_detail_.icons > rig_detail_.from && rig.icon_px > 0.0f && rig.extent > 0.0f && rig.body_known && rig_watched(rig.pos_to) == nullptr) {
		const float px = rig.extent * rig_detail_.pixels / std::max(float(rig_detail_.camera.distance_to(rig.pos_to)), 1.0f);
		const float room = std::clamp((rig.icon_px / std::max(px, 0.01f) - rig_detail_.ratio) / 0.25f, 0.0f, 1.0f);
		amount = std::clamp((rig_detail_.icons - rig_detail_.from) / (rig_detail_.to - rig_detail_.from), 0.0f, 1.0f) * room;
	}
	const uint8_t cover = uint8_t(std::lround(amount * 16.0f));
	// (one that is gone comes back a step later than it went)
	rig.covered = cover >= 16 || (rig.covered && cover == 15);
	const uint8_t drawn = rig.covered ? 16 : cover;
	const bool changed = drawn != rig.cover;
	rig.cover = drawn;
	return changed;
}

// Whether a rig is to be drawn; main thread only where it tells its skins.
bool BarSimNative::rig_in_view(UnitRig& rig, const Vector3& at) {
	if (rig.hidden || rig.covered) return false;
	bool shown = true;
	for (const Plane& plane : rig_planes_) shown = shown && plane.distance_to(at) < RIG_MARGIN;
	return shown || rig_watched(at) != nullptr;
}

const BarSimNative::RigWatch* BarSimNative::rig_watched(const Vector3& at) const {
	for (const RigWatch& watch : rig_watches_)
		if (std::all_of(watch.planes.begin(), watch.planes.end(), [&](const Plane& plane) { return plane.distance_to(at) < RIG_MARGIN; })) return &watch;
	return nullptr;
}

void BarSimNative::watch_unit_rigs(const Array& views) {
	if (views.is_empty() && rig_watches_.empty()) return;
	rig_watches_.clear();
	for (int64_t i = 0; i < views.size(); ++i) {
		const Array view = views[i];
		if (view.size() < 2) continue;     // (no planes would be everything)
		RigWatch watch;
		watch.camera = view[0];
		for (int64_t k = 1; k < view.size(); ++k) watch.planes.push_back(view[k]);
		rig_watches_.push_back(std::move(watch));
	}
	++rig_view_;
}

void BarSimNative::cull_unit_rigs(const Array& frustum) {
	take_planes(frustum);
	for (auto& entry : rigs_) {
		UnitRig& rig = entry.second;
		if (cover_rig(rig)) tell_cover(rig);
		rig.shown = rig_in_view(rig, rig.pos_to);
		rig.view = 0;                      // (looked at in full with the next snapshot)
	}
	++rig_touches_;
}

void BarSimNative::take_planes(const Array& frustum) {
	std::vector<Plane> planes;
	for (int64_t i = 0; i < frustum.size(); ++i) planes.push_back(frustum[i]);
	if (planes.size() == rig_planes_.size() && std::equal(planes.begin(), planes.end(), rig_planes_.begin(), [](const Plane& a, const Plane& b) { return a.normal == b.normal && a.d == b.d; })) return;
	rig_planes_ = std::move(planes);
	++rig_view_;
}

// How far a rig has faded has changed: who draws it is told.
void BarSimNative::tell_cover(UnitRig& rig) {
	++rig_touches_;
	if (rig.skinned)
		for (int skin : rig.skins) rig_skins_[size_t(skin)].dirty = true;
	if (!rig.batched && rig.covered != rig.cover_hid) {
		Node3D* root = Object::cast_to<Node3D>(ObjectDB::get_instance(rig.root));
		if (root != nullptr) root->set_visible(!rig.covered);
		rig.cover_hid = rig.covered;
	}
}

// What the simulation says of a unit now, against what its rig took last.
void BarSimNative::read_rig(int id, UnitRig& rig, bool pieces) const {
	barsim::Sim& sim = *sim_.unsettled();
	const barsim::Unit* u = sim.GetUnit(id);
	const barsim::CUnitScript* script = sim.UnitScript(id);
	RigRead& r = rig.read;
	r.frame = sim.Frame();
	r.pos = Vector3(u->pos.x, u->pos.y, u->pos.z);
	r.yaw = float(double(u->heading) * 3.14159265358979323846 / 32768.0);
	r.right = Vector3(-u->rightdir.x, -u->rightdir.y, -u->rightdir.z);
	r.up = Vector3(u->updir.x, u->updir.y, u->updir.z);
	r.front = Vector3(u->frontdir.x, u->frontdir.y, u->frontdir.z);
	r.tilted_up = u->updir.y < 0.9995f;
	r.speed = u->speed.Length();
	r.velocity = Vector3(u->speed.x, u->speed.y, u->speed.z);
	r.sways = u->def != nullptr && u->def->canMove && !u->def->canFly;
	r.bobs = BobNone;
	if (rig_anim_.waves && u->def != nullptr && !u->beingBuilt && !u->isDead) {
		// (hovering gunships: BAR's IdleHover already bobs and leans them while they hold
		// in the air, about 1.4 elmos; BobAir is kept for units whose scripts do not)
		if (u->moveDef != nullptr && !u->moveDef->isSubmarine) {
			if (u->moveDef->speedModClass == barsim::MoveDef::Ship) r.bobs = BobShip;
			else if (u->moveDef->speedModClass == barsim::MoveDef::Hover) r.bobs = u->inWater ? BobHoverWater : BobHoverLand;
		}
	}
	// (FX-15: standing with life. BAR's scripts move nothing on a standing bot, vehicle or the
	// Cortex commander, measured with sim_native/idle_probe_v1.gd; the Armada commander's own
	// idle is left to play and ours is only its breathing under it)
	r.idles = IdleNone;
	r.still = r.speed < 0.05f;
	if (rig_anim_.idle && u->def != nullptr && u->def->canMove && !u->def->canFly && !u->beingBuilt && !u->isDead
	    && u->moveDef != nullptr && !u->moveDef->isSubmarine) {
		const std::string& name = u->def->name;
		const bool commander = name.size() >= 6 && name.compare(name.size() - 3, 3, "com") == 0;
		if (commander) r.idles = IdleCommander;
		else if (u->moveDef->speedModClass == barsim::MoveDef::KBot) r.idles = IdleBot;
		else if (u->moveDef->speedModClass == barsim::MoveDef::Tank) r.idles = IdleVehicle;
	}
	// (FX-16: a defence tower looks around too; it stands, so only its turret moves. FX-17:
	// so do a nano tower and a factory's nano heads, looking for work)
	// (BAR's factories can move, so as to give orders: what stands is what has no way to move)
	if (rig_anim_.idle && r.idles == IdleNone && rig.glance_piece >= 0 && u->def != nullptr && (!u->def->canMove || u->moveDef == nullptr) && !u->def->canFly && !u->beingBuilt && !u->isDead) {
		if (!u->weapons.empty()) r.idles = IdleTurret;
		else if (u->def->isBuilder || u->def->isFactory) r.idles = IdleFactory;
	}
	// (FX-17: an aircraft parked on the ground: its engines tick over)
	if (rig_anim_.idle && r.idles == IdleNone && u->def != nullptr && u->def->canFly && !u->beingBuilt && !u->isDead && u->air.aircraftState == barsim::AircraftState::Landed)
		r.idles = IdleAircraft;
	// (what its script turns the turret for: a target, aiming lately, building)
	r.flying = u->def != nullptr && u->def->canFly && !u->beingBuilt && !u->isDead && u->air.aircraftState != barsim::AircraftState::Landed;
	r.busy = false;
	r.glance_moved = false;
	r.rotor_axis = -1;
	if (r.idles != IdleNone && rig.glance_piece >= 0) {
		for (const barsim::Weapon& w : u->weapons)
			r.busy = r.busy || w.currentTarget.type != barsim::WeaponTarget::None || r.frame - w.lastAimedFrame < 60;
		if (u->def->isBuilder) r.busy = r.busy || u->builder.curBuild >= 0 || (script != nullptr && script->InBuildStance());
		if (u->def->isFactory) r.busy = r.busy || u->factory.curBuild >= 0 || u->factory.curBuildDefId != 0 || (script != nullptr && script->InBuildStance());
	}
	// a swell running across the map (about 700 elmos from crest to crest), each a
	// little off it by its id
	r.bob_phase = (u->pos.x * 0.6f + u->pos.z * 0.8f) * (6.2831853f / 700.0f) + float(uint32_t(id) * 2654435761u >> 8) * (0.9f / 16777216.0f);
	if (!rig.raw_known || !rig.body_known || r.right != rig.raw_right || r.up != rig.raw_up || r.front != rig.raw_front || r.yaw != rig.yaw_to) {
		Basis axes(r.right, r.up, r.front);
		axes.orthonormalize();
		r.turn = axes.determinant() > 0.0f && axes.is_finite() ? axes.get_rotation_quaternion() : Quaternion(Vector3(0, 1, 0), r.yaw);
	} else {
		r.turn = rig.turn_to;
	}
#ifdef BARSIM_HAS_TRANSPORT
	r.inside = u->tr.inVoid;
#else
	r.inside = false;
#endif
	if (rig.shadow_reach > 0.0f) {
		const barsim::Map& map = sim.GetMap();
		r.ground = map.HeightReal(r.pos.x, r.pos.z);
		// (a unit that stands where it stood, on ground that has not moved)
		if (!rig.shadow_known || rig.shadow_at != r.pos || rig.shadow_ground != r.ground || (r.frame + id) % 15 == 0) {
			const float d = std::max(rig.shadow_reach * 0.5f, 8.0f);
			r.slope_x = (map.HeightReal(r.pos.x + d, r.pos.z) - map.HeightReal(r.pos.x - d, r.pos.z)) / (2.0f * d);
			r.slope_z = (map.HeightReal(r.pos.x, r.pos.z + d) - map.HeightReal(r.pos.x, r.pos.z - d)) / (2.0f * d);
		} else {
			r.slope_x = rig.slope_x;
			r.slope_z = rig.slope_z;
		}
	}
	r.grid_read = false;
	if (rig_anim_.feet && !rig.legs.empty() && !r.tilted_up) {
		// (the ground around a legged unit: where its feet are drawn, place_feet)
		const barsim::Map& map = sim.GetMap();
		const float step = std::max(rig.extent * 0.5f, 12.0f);
		for (int j = 0; j < 3; ++j)
			for (int i = 0; i < 3; ++i)
				r.grid[j * 3 + i] = map.HeightReal(r.pos.x + float(i - 1) * step, r.pos.z + float(j - 1) * step);
		r.grid_read = true;
	}
	r.reload = 0;
	for (const barsim::Weapon& w : u->weapons) r.reload = std::max(r.reload, w.reloadStatus);
	r.moved.clear();
	r.shows.clear();
	r.pieces = pieces;
	r.known = true;
	r.same = rig.body_known && rig.raw_known && r.pos == rig.pos_to && r.yaw == rig.yaw_to && r.right == rig.raw_right && r.up == rig.raw_up && r.front == rig.raw_front && r.inside == rig.hidden
	         && std::max(r.reload, 1) == rig.reload && (rig.pieces.empty() || (script != nullptr && script->localModel.pieces.size() == rig.pieces.size()));
	if (rig.shadow_reach > 0.0f) r.same = r.same && rig.shadow_known && r.ground == rig.shadow_ground && r.slope_x == rig.slope_x && r.slope_z == rig.slope_z;
	if (r.grid_read != rig.grid_known || (r.grid_read && !std::equal(r.grid, r.grid + 9, rig.grid))) r.same = false;
	if (!pieces || script == nullptr || script->localModel.pieces.size() != rig.pieces.size()) return;
	for (size_t i = 0; i < rig.pieces.size(); ++i) {
		const RigPiece& piece = rig.pieces[i];
		const barsim::LocalModelPiece& source = script->localModel.pieces[i];
		if (!(piece.known && source.pos.x == piece.pos[0] && source.pos.y == piece.pos[1] && source.pos.z == piece.pos[2]
		      && source.rot.x == piece.rot[0] && source.rot.y == piece.rot[1] && source.rot.z == piece.rot[2] && source.scale == piece.scale))
		{
			r.moved.push_back({int(i), {source.pos.x, source.pos.y, source.pos.z}, {source.rot.x, source.rot.y, source.rot.z}, source.scale, to_transform(source)});
			if (int(i) == rig.rotor_piece && piece.known) {
				const float d[3] = {std::fabs(source.rot.x - piece.rot[0]), std::fabs(source.rot.y - piece.rot[1]), std::fabs(source.rot.z - piece.rot[2])};
				const int most = d[0] >= d[1] && d[0] >= d[2] ? 0 : (d[1] >= d[2] ? 1 : 2);
				if (d[most] > 0.01f) r.rotor_axis = int8_t(most);
			}
			r.glance_moved = r.glance_moved || int(i) == rig.glance_piece || int(i) == rig.glance_head || int(i) == rig.glance_more[0] || int(i) == rig.glance_more[1] || int(i) == rig.glance_more[2] || int(i) == rig.rotor_piece;
		}
		if (piece.mesh != 0 && int8_t(source.scriptSetVisible) != piece.visible) r.shows.push_back({int(i), source.scriptSetVisible});
	}
	r.same = r.same && r.moved.empty() && r.shows.empty();
	r.same = r.same && r.bobs == rig.bob && r.idles == rig.idle && (r.still || rig.idle_level == 0) && r.busy == rig.glance_busy;
}

// After a step, on its thread: nothing the main thread writes meanwhile is read
// (rig.shown is as of then; who comes into view later is read when it is sampled).
void BarSimNative::prepare_rigs() {
	if (rig_sample_frame_ < 0) return;
	for (auto& entry : rigs_) {
		UnitRig& rig = entry.second;
		rig.read.known = false;
		const int id = entry.first;
		if (sim_.unsettled()->GetUnit(id) == nullptr || size_t(id) >= unit_generations_.size() || unit_generations_[size_t(id)] != rig.generation) continue;
		read_rig(id, rig, rig.read_pieces);
	}
}

// One unit's sample: reads the simulation where that is not done yet, writes the
// rig alone (any thread).
void BarSimNative::sample_rig(int id, UnitRig& rig, int frame, int passed, const Vector3& camera, double far_distance, int64_t far_interval) {
	rig.sampled = false;
	if (!rig.read.known || rig.read.frame != frame || rig_reads_frame_ != frame || rig.frame == frame) {
		read_rig(id, rig, false);
	} else {
		rig.taken_ready = true;
	}
	RigRead& r = rig.read;
	r.known = false;                       // (once)
	const Vector3 at = r.pos;
	bool moved_on = false;                 // (a step's way, not a jump)
	if (rig.node != 0) {
		rig.raw_right = r.right;
		rig.raw_up = r.up;
		rig.raw_front = r.front;
		rig.raw_known = true;
		// what its own speed does not explain is a jump, not a move
		const float reach = float(passed) * r.speed * 1.5f + RIG_TELEPORT;
		const bool blend = rig.body_known && passed >= 1 && at.distance_squared_to(rig.pos_to) <= reach * reach;
		// (one that has jumped is put there, whatever it was drawn at)
		const bool jumped = rig.body_known && !blend && (at != rig.pos_to || r.yaw != rig.yaw_to || r.turn != rig.turn_to);
		moved_on = blend;
		if (!rig.body_known || passed >= 1) {
			// how far its tracks rolled and it turned in this step (ANIM-1: by
			// simulation time, drawn between the two)
			rig.roll_from = rig.roll_to;
			rig.turn_from_sum = rig.turn_to_sum;
			if (blend) {
				rig.roll_to += double((at - rig.pos_to).dot(r.turn.xform(Vector3(0, 0, 1))));
				rig.turn_to_sum += double(Math::wrapf(double(r.yaw) - double(rig.yaw_to), -godot::Math::PI, godot::Math::PI));
			}
			rig.pos_from = blend ? rig.pos_to : at;
			rig.yaw_from = blend ? rig.yaw_to : r.yaw;
			rig.turn_from = blend ? rig.turn_to : r.turn;
		}
		rig.pos_to = at;
		rig.yaw_to = r.yaw;
		rig.turn_to = r.turn;
		rig.tilted = r.tilted_up || rig.turn_from.angle_to(Quaternion(Vector3(0, 1, 0), rig.yaw_from)) > 0.02f;
		rig.body_moving = !rig.body_known || rig.pos_from != rig.pos_to || rig.yaw_from != rig.yaw_to || rig.turn_from != rig.turn_to || rig.body_applied != 1.0f || jumped;
		if (rig.body_moving && (passed >= 1 || !rig.body_known)) rig.body_applied = -1.0f;   // a new way to go: to be written whatever the fraction
		rig.body_known = true;
		if (rig.hidden != r.inside) {
			rig.hidden = r.inside;
			rig.stale = true;
			rig.vis_due = true;
		}
	}
	if (r.grid_read) {
		if (!rig.grid_known || !std::equal(r.grid, r.grid + 9, rig.grid)) rig.stale = true;
		std::copy(r.grid, r.grid + 9, rig.grid);
		rig.grid_step = std::max(rig.extent * 0.5f, 12.0f);
		rig.grid_at = at;
		rig.grid_known = true;
	} else if (rig.grid_known) {
		rig.grid_known = false;
		rig.stale = true;
	}
	if (rig.shadow_reach > 0.0f) {
		if (rig.slope_x != r.slope_x || rig.slope_z != r.slope_z) ++rig_touches_;
		rig.slope_x = r.slope_x;
		rig.slope_z = r.slope_z;
		rig.shadow_at = at;
		rig.shadow_ground = r.ground;
		rig.shadow_known = true;
	}
	// a weapon that has fired says it will be ready later than it said before
	// (stunned ones put it off by a frame at a time)
	bool fired_now = false;
	if (r.reload > rig.reload + 3 && rig.reload > 0) {
		rig.fired = frame;
		rig.stale = true;
		fired_now = true;
	}
	if (rig_motion_.on || rig.swaying) sway_rig(rig, r, passed, moved_on, fired_now);
	if (r.bobs != rig.bob) rig.stale = true;   // (drawn level once more when it stops)
	rig.bob = r.bobs;
	rig.bob_phase = r.bob_phase;
	rig.bob_frame = frame;
	if (r.idles != rig.idle) rig.idle_level = 0;
	rig.idle_hash = uint32_t(id) * 2654435761u;
	rig.idle = r.idles;
	if (rig.idle_level == 0) rig.rotor_since = frame;
	if (rig.idle == IdleNone) rig.idle_level = 0;
	else if (r.still) rig.idle_level = std::min(rig.idle_level + std::max(passed, 1), IDLE_RAMP);
	else {
		if (rig.idle_level > 0) rig.stale = true;   // (drawn as it settles back)
		rig.idle_level = std::max(rig.idle_level - 4 * std::max(passed, 1), 0);
	}
	// (FX-16) looking around: only after it has stood a while, never while its script
	// has the turret (aiming, a target, building, firing, or turning it itself)
	if (r.glance_moved) rig.glance_script_frame = frame;
	rig.walk_speed = r.speed;
	if (r.rotor_axis >= 0) rig.rotor_axis = r.rotor_axis;
	rig.flying = r.flying;
	rig.glance_busy = r.busy;
	if (glance_free(rig, frame)) {
		rig.glance_level = std::min(rig.glance_level + std::max(passed, 1), GLANCE_RAMP);
	} else if (rig.glance_level > 0) {
		rig.stale = true;                  // (drawn as it gives the turret back)
		rig.glance_level = std::max(rig.glance_level - 6 * std::max(passed, 1), 0);
	}
	rig.reload = std::max(r.reload, 1);
	if (rig.fired > 0 && frame - rig.fired > 300) {
		rig.fired = 0;                     // cold again
		rig.stale = true;
	}
	rig.cover_changed = cover_rig(rig);
	const bool shown = rig_in_view(rig, at);
	int64_t interval = 1;
	float away = float(camera.distance_to(at));
	if (const RigWatch* watch = rig_watched(at)) away = std::min(away, float(watch->camera.distance_to(at)));
	if (rig_detail_.pixels > 0.0f && rig.extent > 0.0f) {
		const float px = rig.extent * rig_detail_.pixels / std::max(away, 1.0f);
		for (size_t i = 0; i + 1 < rig_detail_.rates.size(); i += 2)
			if (px < rig_detail_.rates[i]) interval = std::max<int64_t>(int64_t(rig_detail_.rates[i + 1]), 1);
	} else if (far_distance > 0.0 && away > far_distance) {
		interval = std::max<int64_t>(far_interval, 1);
	}
	const bool far = interval > 1;
	rig.interval = interval;
	rig.view = rig_view_;
	if (shown != rig.shown) ++rig_touches_;
	rig.shown = shown;
	rig.read_pieces = shown && (!far || (frame + 1 + id) % interval == 0);
	if (rig.pieces.empty()) {
		rig.calm = true;
		return;
	}
	if (rig.frame == frame) return;        // taken already: only the view has changed
	if (rig.frame >= 0 && (!shown || (far && (frame + id) % interval != 0))) {
		rig.moving = false;                // what it last showed stays
		return;
	}
	const bool blend = rig.frame >= 0 && !far && frame - rig.frame <= RIG_BLEND_GAP;
	if (!r.pieces) read_rig(id, rig, true);
	// (what the pieces read here say: its script turned what we turn, FX-16/17)
	if (r.glance_moved) rig.glance_script_frame = frame;
	if (r.rotor_axis >= 0) rig.rotor_axis = r.rotor_axis;
	r.known = false;
	rig.frame = frame;
	rig.moving = false;
	rig.sampled = true;
	rig.calm = r.moved.empty() && r.shows.empty();
	for (RigPiece& piece : rig.pieces) {
		if (piece.due) piece.from = piece.to;
		// still to be brought to its place where it stopped short of where the last
		// blend was going
		piece.due = piece.applied != 1.0f;
		rig.moving = rig.moving || piece.due;
	}
	rig.calm = rig.calm && !rig.moving;
	for (const RigRead::Moved& m : r.moved) {
		RigPiece& piece = rig.pieces[size_t(m.piece)];
		std::copy(m.pos, m.pos + 3, piece.pos);
		std::copy(m.rot, m.rot + 3, piece.rot);
		piece.scale = m.scale;
		piece.to = m.to;
		if (!piece.known || !blend) piece.from = piece.to;
		piece.known = true;
		piece.due = true;
		piece.applied = -1.0f;             // (to be brought there, even if the next sample comes before a frame is drawn)
		rig.moving = true;
	}
	for (const RigRead::Shows& s : r.shows) {
		RigPiece& piece = rig.pieces[size_t(s.piece)];
		piece.visible = int8_t(s.visible);
		piece.vis_due = true;
		rig.piece_vis_due = true;
		rig.stale = true;
	}
}

// Whether a rig that has come to rest can be left as it is: what the step's thread
// read of it is what it took last, and it is looked at in the same way. (What a full
// look would then do, sample_rig, is done here: its turn to be posed passes.)
bool BarSimNative::rest_rig(int id, UnitRig& rig, int frame, int passed) {
	RigRead& r = rig.read;
	if (!rig_sleep_ || !r.known || !r.same || passed < 1 || r.frame != frame || rig_reads_frame_ != frame || rig.frame == frame || !rig.calm || rig.view != rig_view_) return false;
	if (rig.body_moving || rig.moving || rig.stale || rig.fired != 0 || rig.node == 0 || rig.vis_due || rig.piece_vis_due) return false;
	if (rig.swaying || (rig.sway_known && rig.sway_velocity != Vector3())) return false;   // (its sway is to be let go)
	if (!rig.batched && rig.covered != rig.cover_hid) return false;
	const bool far = rig.interval > 1;
	const bool turn = !rig.pieces.empty() && rig.shown && (!far || (frame + id) % rig.interval == 0);
	if (turn && !r.pieces) return false;
	r.known = false;
	++rig_ready_;
	rig.read_pieces = rig.shown && (!far || (frame + 1 + id) % rig.interval == 0);
	rig.sampled = turn;
	if (turn) rig.frame = frame;
	rig.bob_frame = frame;
	if (rig.idle != IdleNone && rig.idle_level < IDLE_RAMP) rig.idle_level = std::min(rig.idle_level + passed, IDLE_RAMP);
	if (glance_free(rig, frame) && rig.glance_level < GLANCE_RAMP) rig.glance_level = std::min(rig.glance_level + passed, GLANCE_RAMP);
	return true;
}

void BarSimNative::helper_priority(int worker) const {
#ifdef __APPLE__
	// (as the thread that waits for it)
	static thread_local bool told = false;
	if (worker == 0 || told) return;
	told = true;
	pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
#else
	(void)worker;
#endif
}

int64_t BarSimNative::sample_unit_rigs(const Array& frustum, const Vector3& camera, double far_distance, int64_t far_interval) {
	if (!sim_) return 0;                   // (waits for a step that is under way)
	take_planes(frustum);
	if (camera != rig_sampled_for_.camera || far_distance != rig_sampled_for_.far_distance || far_interval != rig_sampled_for_.far_interval) {
		rig_sampled_for_ = {camera, far_distance, far_interval};
		++rig_view_;
	}
	barsim::Sim& sim = *sim_.quiet();
	const int frame = sim.Frame();
	const int passed = rig_sample_frame_ >= 0 ? frame - rig_sample_frame_ : 0;
	rig_sample_frame_ = frame;
	rig_list_.clear();
	rig_asleep_ = 0;
	int64_t sampled = 0;
	for (auto it = rigs_.begin(); it != rigs_.end();) {
		UnitRig& rig = it->second;
		const int id = it->first;
		if (rig.ghost) {
			if (!ghost_rig(rig, frame)) {
				touch_rigs();
				leave_batches(rig);
				free_skin(rig);
				it = rigs_.erase(it);
				relist(id);
				continue;
			}
			rig.shown = rig_in_view(rig, rig.pos_to);
			++it;
			continue;
		}
		if (rest_rig(id, rig, frame, passed)) {
			++rig_asleep_;
			sampled += rig.sampled;
			++it;
			continue;
		}
		const barsim::Unit* u = sim.GetUnit(id);
		const barsim::CUnitScript* script = sim.UnitScript(id);
		if (u == nullptr || size_t(id) >= unit_generations_.size() || unit_generations_[size_t(id)] != rig.generation
		    || (!rig.pieces.empty() && (script == nullptr || script->localModel.pieces.size() != rig.pieces.size()))) {
			touch_rigs();
			leave_batches(rig);
			free_skin(rig);
			it = rigs_.erase(it);
			relist(id);
			continue;
		}
		rig_list_.emplace_back(id, &rig);
		++it;
	}
	rig_run(rig_list_.size(), 16, 64, [&](size_t begin, size_t end) {
		for (size_t i = begin; i < end; ++i) sample_rig(rig_list_[i].first, *rig_list_[i].second, frame, passed, camera, far_distance, far_interval);
	});
	for (const auto& entry : rig_list_) {
		UnitRig& rig = *entry.second;
		sampled += rig.sampled;
		rig_ready_ += std::exchange(rig.taken_ready, false);
		if (rig.vis_due) {
			rig.vis_due = false;
			Node3D* node = Object::cast_to<Node3D>(ObjectDB::get_instance(rig.node));
			if (node != nullptr) node->set_visible(!rig.hidden);
		}
		if (rig.shadow_reach > 0.0f) {
			const bool on_ground = rig.shadow_ground > -2.0f;
			if (on_ground != rig.shadow_on_ground) {
				++rig_touches_;
				rig.shadow_on_ground = on_ground;
				Node3D* decal = Object::cast_to<Node3D>(ObjectDB::get_instance(rig.shadow));
				if (decal != nullptr) {
					// (hidden, it does not follow its unit: each child costs as much as the unit's own node)
					if (decal->is_set_as_top_level() != on_ground) {
						decal->set_as_top_level(on_ground);
						if (!on_ground) decal->set_transform(Transform3D());
					}
					decal->set_visible(!on_ground);
				}
			}
		}
		if (rig.cover_changed || (!rig.batched && rig.covered != rig.cover_hid)) tell_cover(rig);
		if (rig.piece_vis_due) {
			rig.piece_vis_due = false;
			for (RigPiece& piece : rig.pieces) {
				if (!piece.vis_due) continue;
				piece.vis_due = false;
				Node3D* mesh = Object::cast_to<Node3D>(ObjectDB::get_instance(piece.mesh));
				if (mesh != nullptr) mesh->set_visible(piece.visible != 0);
			}
		}
	}
	rig_sampled_ = sampled;
	return sampled;
}

// The unit's block of the piece texture, from where its pieces are.
void BarSimNative::write_skin(const UnitRig& rig) {
	float* texel = skin_texels_.data() + size_t(rig.block) * 4;
	std::copy(rig.look, rig.look + 4, texel);
	// two more numbers ride on the whole part of two of these (skinned_code in
	// command_native_rigs_v1.gd takes them apart): the frame it last fired in, and how
	// far its tracks have rolled in sixteenths of an elmo
	texel[0] = float(rig.fired > 0 ? 1 + rig.fired % 4095 : 0) + std::clamp(rig.look[0], 0.0f, 1.0f) * 0.999f;
	// and each side's (ANIM-1, "tracks"): the left (+x) on that of .a, the right on
	// that of .g; turning about its middle rolls them opposite ways
	const float turn = rig_anim_.tracks ? rig.turned * (rig.track_half > 0.0f ? rig.track_half : rig.extent * 0.3f) : 0.0f;
	const float left = (rig.travel - turn) * 16.0f, right = (rig.travel + turn) * 16.0f;
	// Floor before wrapping: adding 65536 first can round a tiny reverse step to 65536.
	const auto wrapped_steps = [](float value) {
		const float steps = std::floor(value);
		return steps - std::floor(steps / 65536.0f) * 65536.0f;
	};
	texel[3] = wrapped_steps(left) + std::clamp(rig.look[3], 0.0f, 1.0f) * 0.9f;
	const float right_steps = wrapped_steps(right);
	const float packed = right_steps + std::clamp(rig.look[1], 0.0f, 1.0f) * 0.999f;
	// At 32768..65535 the float spacing is 1/256. Only repair a carry into the track count.
	texel[1] = packed >= right_steps + 1.0f ? right_steps + 255.0f / 256.0f : packed;
	for (const RigPiece& piece : rig.pieces) {
		if (piece.slot < 0) continue;
		float* out = texel + 4 + piece.slot * 12;
		if (piece.visible == 0) {
			std::fill(out, out + 12, 0.0f);
			continue;
		}
		const Transform3D t = piece.world * piece.mesh_rel;
		for (int row = 0; row < 3; ++row) {
			*out++ = t.basis.rows[row].x;
			*out++ = t.basis.rows[row].y;
			*out++ = t.basis.rows[row].z;
			*out++ = t.origin[row];
		}
	}
}

// How a unit rides what holds it up, `a` of the way into the step after its last
// sample, on top of what its script does (ANIM-2, measured 2026-11-28: BAR's boats
// rock about half a degree and never heave, one not at all; its hovercraft heave about
// an elmo and never lean; its gunships bob by their own script, so they are left be). Heave (elmos), pitch and
// roll (radians) from slow sines of simulation time: a swell that runs across the map,
// so neighbours rise one after another. Small hulls move more and quicker than great
// ones. Nothing of the simulation reads it.
Transform3D BarSimNative::bob_pose(const UnitRig& rig, float a) {
	const float t = (float(rig.bob_frame) + std::clamp(a, 0.0f, 1.0f)) / 30.0f;
	const float p = rig.bob_phase;
	const float size = std::clamp(24.0f / std::max(rig.extent, 1.0f), 0.35f, 1.6f);
	float heave = 0.0f, pitch = 0.0f, roll = 0.0f, quick = 1.0f;
	switch (rig.bob) {
	case BobShip: heave = 2.2f; pitch = 0.018f; roll = 0.034f; quick = 1.0f; break;
	case BobHoverWater: heave = 0.35f; pitch = 0.012f; roll = 0.022f; quick = 1.7f; break;
	case BobHoverLand: heave = 0.0f; pitch = 0.004f; roll = 0.008f; quick = 2.4f; break;
	case BobAir: heave = 1.8f; pitch = 0.012f; roll = 0.018f; quick = 0.8f; break;
	default: return Transform3D();
	}
	const float w = quick * std::sqrt(size);
	heave *= size;
	pitch *= size;
	roll *= size;
	const float y = heave * (0.65f * std::sin(1.31f * w * t - p) + 0.35f * std::sin(2.17f * w * t - 1.7f * p + 1.1f));
	// (the hull pitches as the swell passes under it: a quarter turn behind its heave)
	const float x = pitch * (0.7f * std::cos(1.31f * w * t - p) + 0.3f * std::sin(1.73f * w * t + 0.4f * p));
	const float z = roll * (0.75f * std::sin(0.83f * w * t + 0.7f * p) + 0.25f * std::sin(1.91f * w * t + 2.9f * p));
	return Transform3D(Basis::from_euler(Vector3(x, 0.0f, z)), Vector3(0.0f, y, 0.0f));
}

// How a unit stands when it is still (FX-15, R-0349 "give each unit ... its own
// personality ... when it's sitting still, does it kind of move up and down a little"),
// `a` of the way into the step, grown in over IDLE_RAMP frames of rest. A bot breathes
// (rises and falls, its chest lifting) and now and then shifts its weight from foot to
// foot; a commander the same, slower and deeper, settling its shoulders every few
// seconds; under a vehicle an engine idles, a quick shiver and a slow rock on its
// springs. Small units quicker, great ones slower; each its own pace by its id, so a
// group never moves as one. On top of what its script does; nothing of the simulation
// reads it.
Transform3D BarSimNative::idle_pose(const UnitRig& rig, float a) {
	const float t = (float(rig.bob_frame) + std::clamp(a, 0.0f, 1.0f)) / 30.0f;
	const float grown = std::clamp((float(rig.idle_level) + std::clamp(a, 0.0f, 1.0f) * (rig.idle_level < IDLE_RAMP ? 1.0f : 0.0f)) / float(IDLE_RAMP), 0.0f, 1.0f);
	const float g = grown * grown * (3.0f - 2.0f * grown);
	if (g <= 0.0f) return Transform3D();
	const float size = std::clamp(24.0f / std::max(rig.extent, 1.0f), 0.35f, 1.6f);   // 1: a unit 24 elmos across
	const float big = std::clamp(rig.extent, 6.0f, 80.0f);
	// its own pace and phase (its id)
	const uint32_t h = rig.idle_hash;
	const float pace = 0.85f + 0.3f * float(h >> 24) / 255.0f;
	const float p = 6.2831853f * float((h >> 8) & 0xffff) / 65535.0f;
	float heave = 0.0f, pitch = 0.0f, roll = 0.0f;
	switch (rig.idle) {
	case IdleBot:
	case IdleCommander: {
		const bool commander = rig.idle == IdleCommander;
		// breathing: in quicker than out (a sine pushed to its top)
		const float breath_hz = (commander ? 0.24f : 0.34f) * pace * std::sqrt(size);
		const float b = std::sin(6.2831853f * breath_hz * t + p);
		const float breath = b + 0.25f * b * b;
		heave = breath * big * (commander ? 0.016f : 0.013f);
		pitch = -breath * (commander ? 0.010f : 0.008f);
		// weight from one foot to the other: held, then moved over
		const float w = std::sin(6.2831853f * 0.085f * pace * t + 1.7f * p);
		roll = (w * w * w * 0.6f + w * 0.4f) * (commander ? 0.016f : 0.012f) * std::sqrt(size);
		if (commander) {
			// settling its shoulders about every seven seconds: a short dip and a lift
			const float cycle = std::fmod(t * pace / 7.0f + p / 6.2831853f, 1.0f);
			const float d = (cycle - 0.5f) / 0.05f;
			const float settle = std::exp(-d * d);
			heave -= settle * big * 0.02f;
			pitch += settle * 0.012f;
		}
		break;
	}
	case IdleVehicle: {
		// the engine: a quick shiver (two notes, so it is never a pure buzz) ...
		const float rev = 14.0f * pace * std::sqrt(size);
		const float buzz = 0.6f * std::sin(rev * t + p) + 0.4f * std::sin(1.618f * rev * t + 2.0f * p);
		heave = buzz * std::clamp(big * 0.006f, 0.05f, 0.25f);
		pitch = buzz * 0.0025f * size;
		// ... and the hull rocking slowly on its springs
		pitch += 0.004f * std::sin(6.2831853f * 0.45f * pace * t + p) * std::sqrt(size);
		roll = 0.003f * std::sin(6.2831853f * 0.31f * pace * t + 2.3f * p) * std::sqrt(size);
		break;
	}
	case IdleAircraft: {
		// parked: its engines tick over (a finer, quicker shiver than a tank's) and it
		// settles a little on its gear now and then
		const float rev = 22.0f * pace * std::sqrt(size);
		const float buzz = 0.6f * std::sin(rev * t + p) + 0.4f * std::sin(1.414f * rev * t + 2.0f * p);
		heave = buzz * std::clamp(big * 0.003f, 0.03f, 0.12f);
		pitch = buzz * 0.0015f * size + 0.003f * std::sin(6.2831853f * 0.21f * pace * t + p) * std::sqrt(size);
		roll = 0.002f * std::sin(6.2831853f * 0.17f * pace * t + 2.0f * p) * std::sqrt(size);
		break;
	}
	default: return Transform3D();
	}
	return Transform3D(Basis::from_euler(Vector3(pitch * g, 0.0f, roll * g)), Vector3(0.0f, heave * g, 0.0f));
}

// Each piece where it is drawn, from the body down (parents come first): as its script
// has it, and the glance piece and the head turned about their own up as the unit looks
// about (FX-16; what they carry turns with them).
void BarSimNative::chain_pieces(UnitRig& rig, const Transform3D& body) {
	for (size_t i = 0; i < rig.pieces.size(); ++i) {
		RigPiece& piece = rig.pieces[i];
		piece.world = (piece.parent >= 0 ? rig.pieces[size_t(piece.parent)].world : body) * piece.written;
		float turn = 0.0f;
		if (int(i) == rig.glance_piece) turn = rig.glance_now[0];
		else if (int(i) == rig.glance_head) turn = rig.glance_now[1];
		else if (int(i) == rig.glance_more[0]) turn = rig.glance_now[2];
		else if (int(i) == rig.glance_more[1]) turn = rig.glance_now[3];
		else if (int(i) == rig.glance_more[2]) turn = rig.glance_now[4];
		else if (int(i) == rig.rotor_piece && rig.rotor_now != 0.0f && rig.rotor_axis >= 0) {
			piece.world = piece.world * Transform3D(Basis(Vector3(rig.rotor_axis == 0, rig.rotor_axis == 1, rig.rotor_axis == 2), rig.rotor_now));
			continue;
		}
		if (turn != 0.0f) piece.world = piece.world * Transform3D(Basis(Vector3(0, 1, 0), turn));
	}
}

// How a biped walks with weight (FX-17, R-0349 "if it's a commander, how is it walking?"),
// from where its own script has its feet this frame: its body rolls over the foot it
// stands on (the lower one), its shoulders twist against its stride (the foot ahead), and
// it leans into its pace. A commander heavier. BAR's Cortex commander walks bolt upright
// (sim_native/life_probe_v1.gd: no roll at all), the Armada one rolls 0.07 rad. Returns
// the body's turn; `twist` its shoulders'. View only.
Transform3D BarSimNative::walk_pose(const UnitRig& rig, float* twist) {
	*twist = 0.0f;
	Vector3 foot[2];
	for (int l = 0; l < 2; ++l) {
		Transform3D m = rig.pieces[0].written;
		for (int link : rig.legs[size_t(l)].chain) m = m * rig.pieces[size_t(link)].written;
		foot[l] = rig.root_rel.xform(m.origin);
	}
	const bool commander = rig.idle == IdleCommander;
	const float s_lift = std::max(rig.extent * 0.05f, 1.0f), s_stride = std::max(rig.extent * 0.12f, 2.0f);
	const float side = foot[0].x >= foot[1].x ? 1.0f : -1.0f;
	// (smoothly to a full weight: x / (1 + |x|), twice, clamped)
	auto soft = [](float x) { return std::clamp(2.0f * x / (1.0f + std::fabs(x)), -1.0f, 1.0f); };
	const float on_first = soft((foot[1].y - foot[0].y) / s_lift);       // its weight on foot 0
	const float ahead = soft((foot[0].z - foot[1].z) / s_stride);       // foot 0 ahead
	const float pace = std::clamp(rig.walk_speed / 1.5f, 0.0f, 1.0f);
	const float into = std::clamp(rig.walk_speed / 0.3f, 0.0f, 1.0f);  // (set off, then full)
	const float roll = -(commander ? 0.045f : 0.03f) * on_first * side * into;
	const float lean = (commander ? 0.05f : 0.04f) * pace;
	*twist = (commander ? 0.09f : 0.07f) * ahead * side * into;
	return Transform3D(Basis::from_euler(Vector3(lean, 0.0f, roll)), Vector3());
}

// A parked aircraft's rotor turning over (FX-17): from rest, up to a slow turn, from the
// frame its rest began; about its own up.
float BarSimNative::idle_rotor(const UnitRig& rig, float a) {
	const float rested = (float(rig.idle_level) + std::clamp(a, 0.0f, 1.0f) * (rig.idle_level < IDLE_RAMP ? 1.0f : 0.0f)) / 30.0f;
	const float since = (float(rig.bob_frame - rig.rotor_since) + std::clamp(a, 0.0f, 1.0f)) / 30.0f;
	if (rested <= 0.0f || since <= 0.0f) return 0.0f;
	const float rate = 6.2831853f * (0.3f + 0.15f * float((rig.idle_hash >> 20) & 0xff) / 255.0f);
	const float ramp = 1.5f;
	return std::fmod(rate * (since - ramp * (1.0f - std::exp(-since / ramp))), 6.2831853f);
}

// Whether a standing unit may look around now (FX-16): it has stood a while, and its
// script has not had the turret lately (a target, aiming, building, firing, turning it).
bool BarSimNative::glance_free(const UnitRig& rig, int frame) {
	return rig.idle != IdleNone && rig.glance_piece >= 0 && rig.idle_level >= IDLE_RAMP && !rig.glance_busy
	       && frame - rig.glance_script_frame >= 45 && (rig.fired == 0 || frame - rig.fired >= 90);
}

// Where a standing unit is looking (FX-16, R-0349 "think about a first-person shooter
// when ... you're not using your character. Like there's still some movement in it"),
// radians about the glance piece's up, `a` of the way into the step: it holds a look
// for a few seconds, then turns to another, now and then straight ahead again, eased
// in and out; a head leads its torso and looks a little further. A bot is quick about
// it, a commander steadier, a tank's turret slow and heavy, a tower sweeps wide. Its
// own rhythm and choices by its id; a pure function of simulation time.
float BarSimNative::idle_glance(const UnitRig& rig, float a, int which) {
	const bool head = which == 1;
	if (rig.glance_piece < 0 || rig.glance_level <= 0 || rig.idle == IdleNone) return 0.0f;
	const float f = std::clamp(a, 0.0f, 1.0f);
	const float grown = std::clamp((float(rig.glance_level) + f * (rig.glance_level < GLANCE_RAMP ? 1.0f : 0.0f)) / float(GLANCE_RAMP), 0.0f, 1.0f);
	const float g = grown * grown * (3.0f - 2.0f * grown);
	if (g <= 0.0f) return 0.0f;
	float reach = 0.45f, speed = 1.8f, hold = 3.0f;
	switch (rig.idle) {
	case IdleCommander: reach = 0.55f; speed = 1.1f; hold = 3.6f; break;
	case IdleVehicle: reach = 0.6f; speed = 0.8f; hold = 3.8f; break;
	case IdleTurret: reach = 1.3f; speed = 0.6f; hold = 4.2f; break;
	case IdleFactory: reach = 0.5f; speed = 0.5f; hold = 5.0f; break;
	default: break;
	}
	// (a factory's other heads: each its own rhythm)
	const uint32_t h = which >= 2 ? (rig.idle_hash ^ (uint32_t(which) * 0x85ebca6bu)) * 0xc2b2ae35u : rig.idle_hash;
	hold += 2.5f * float((h >> 4) & 0xff) / 255.0f;
	const float t = (float(rig.bob_frame) + f) / 30.0f + hold * float((h >> 12) & 0xff) / 255.0f;
	const float k = std::floor(t / hold);
	const float in = t - k * hold;
	// (the look it takes in a stretch: one side, then mostly the other, a good way over,
	// now and then straight ahead again, never twice running)
	auto mixed = [&](int64_t n) {
		uint32_t x = h + uint32_t(n) * 0x9E3779B9u;
		x ^= x >> 16; x *= 0x85ebca6bu; x ^= x >> 13; x *= 0xc2b2ae35u; x ^= x >> 16;
		return x;
	};
	auto ahead = [&](int64_t n) { return float(mixed(n) & 0xff) / 255.0f < 0.15f; };
	auto pick = [&](float stretch, float* wait) {
		const int64_t n = int64_t(stretch);
		const uint32_t x = mixed(n);
		if (wait != nullptr) *wait = float((x >> 24) & 0xff) / 255.0f;
		if (ahead(n) && !ahead(n - 1)) return 0.0f;
		const float side = ((n & 1) == 0) != (float((x >> 8) & 0xff) / 255.0f < 0.15f) ? 1.0f : -1.0f;
		return side * (0.45f + 0.55f * float((x >> 16) & 0xff) / 255.0f) * reach * ((h & 1) != 0 ? 1.0f : -1.0f);
	};
	float wait = 0.0f;
	const float from = pick(k - 1.0f, nullptr);
	const float to = pick(k, &wait);
	const float turn = std::clamp(std::fabs(to - from) / speed, 0.35f, hold * 0.7f);
	const float start = wait * 0.35f * (hold - turn);
	float u = std::clamp((in - start + (head ? 0.15f : 0.0f)) / (head ? turn * 0.7f : turn), 0.0f, 1.0f);
	u = u * u * u * (u * (u * 6.0f - 15.0f) + 10.0f);
	const float look = from + (to - from) * u;
	return (head ? 0.45f * look : look) * g;
}

// One rig, `a` of the way: what is drawn in batches touches nothing but the rig
// and its own block (any thread), its node's place is left in node_to.
int64_t BarSimNative::apply_rig(UnitRig& rig, float a, bool own_nodes) {
	int64_t written = 0;
	bool changed = rig.stale;
	if (rig.swaying) {
		if (rig_motion_.on) {
			pose_sway(rig, a);
		} else {                           // (switched off while it swayed: straight now)
			for (int c = 0; c < 3; ++c) rig.sway_x[c] = rig.sway_v[c] = rig.sway_goal[c] = 0.0;
			for (float& p : rig.sway_pose) p = 0.0f;
			rig.swaying = false;
		}
		changed = true;
	}
	if (rig.bob != BobNone && rig.shown) changed = true;
	const bool idling = rig_motion_.life && rig.idle != IdleNone && rig.idle_level > 0 && rig.shown;
	if (idling) changed = true;
	if (rig.node != 0 && rig.body_moving) {
		const bool still = rig.pos_from == rig.pos_to && rig.yaw_from == rig.yaw_to && rig.turn_from == rig.turn_to;
		// (under its icon, or where no view sees it, its node is put where it is once a step:
		// who picks or reads it there is within a step's way, far less than a pixel)
		const float at = still || rig.covered || (rig.batched && !rig.shown) ? 1.0f : a;
		if (at != rig.body_applied) {
			const float yaw = at >= 1.0f ? rig.yaw_to : (at <= 0.0f ? rig.yaw_from : float(Math::lerp_angle(rig.yaw_from, rig.yaw_to, at)));
			const Vector3 here = rig.pos_from.lerp(rig.pos_to, at);
			rig.node_to = Transform3D(Basis(Vector3(0, 1, 0), yaw), here);
			rig.node_due = true;
			if (own_nodes && rig.root != 0 && (rig.tilted || rig.tilt_written)) {
				const Quaternion turn = rig.turn_from.slerp(rig.turn_to, at);
				Node3D* root = Object::cast_to<Node3D>(ObjectDB::get_instance(rig.root));
				if (root != nullptr) root->set_transform(Transform3D(rig.tilted ? Basis(Quaternion(Vector3(0, 1, 0), yaw).inverse() * turn) : Basis(), root->get_position()));
				rig.tilt_written = rig.tilted;
			}
			changed = true;
			rig.travel = float(rig.roll_from + (rig.roll_to - rig.roll_from) * double(at));
			rig.turned = float(rig.turn_from_sum + (rig.turn_to_sum - rig.turn_from_sum) * double(at));
		}
		rig.body_applied = at;
		if (still) rig.body_moving = false;
	}
	if (rig.moving) {
		for (RigPiece& piece : rig.pieces) {
			if (!piece.due) continue;
			const bool still = piece.from == piece.to;
			if (still && piece.applied == 1.0f && piece.written == piece.to) continue;
			const Transform3D t = (still || a >= 1.0f) ? piece.to : (a <= 0.0f ? piece.from : piece.from.interpolate_with(piece.to, a));
			piece.applied = (still || a >= 1.0f) ? 1.0f : a;
			if (t == piece.written && piece.ever) continue;
			if (own_nodes) {
				Node3D* pivot = Object::cast_to<Node3D>(ObjectDB::get_instance(piece.pivot));
				if (pivot == nullptr) continue;
				pivot->set_transform(t);
			}
			piece.written = t;
			piece.ever = true;
			changed = true;
			++written;
		}
	}
	const bool drawn = rig.batched && rig.shown;
	if (!drawn || rig.covered) rig.jets_drawn = rig.lamps_drawn = rig.heats_drawn = false;
	rig.wrote = rig.batched && (changed || rig.stale || drawn != rig.drawn);
	if (rig.wrote && drawn) {
		const float at = rig.body_applied < 0.0f ? 1.0f : rig.body_applied;
		Transform3D core = Transform3D(Basis(rig.turn_from.slerp(rig.turn_to, at)), rig.pos_from.lerp(rig.pos_to, at));
		if (rig.sway_pose[0] != 0.0f || rig.sway_pose[1] != 0.0f || rig.sway_pose[2] != 0.0f)
			core = core * Transform3D(Basis::from_euler(Vector3(rig.sway_pose[0], 0, rig.sway_pose[1])), Vector3(0, 0, -rig.sway_pose[2]));
		if (rig.bob != BobNone) {
			core = core * bob_pose(rig, a);
			++rig_bobbing_;
		}
		if (idling) {
			core = core * idle_pose(rig, a);
			++rig_idling_;
		}
		float twist = 0.0f;
		if (rig_motion_.on && rig_motion_.walk && rig.biped && rig.legs.size() == 2 && rig.walk_speed > 0.08f && !rig.covered) {
			core = core * walk_pose(rig, &twist);
			++rig_walking_;
		}
		const Transform3D body = core * rig.root_rel;
		for (float& look : rig.glance_now) look = 0.0f;
		rig.rotor_now = 0.0f;
		const int count = int(rig.pieces.size());
		if (idling && rig.glance_level > 0 && rig.glance_piece >= 0 && rig.glance_piece < count) {
			rig.glance_now[0] = idle_glance(rig, a, 0);
			rig.glance_now[1] = rig.glance_head >= 0 && rig.glance_head < count ? idle_glance(rig, a, 1) : 0.0f;
			for (int k = 0; k < 3; ++k)
				if (rig.glance_more[k] >= 0 && rig.glance_more[k] < count) rig.glance_now[2 + k] = idle_glance(rig, a, 2 + k);
			++rig_glancing_;
		}
		// (its shoulders against its stride, while its script does not aim with them)
		if (twist != 0.0f && rig.glance_piece >= 0 && rig.glance_piece < count && !rig.glance_busy && rig.read.frame - rig.glance_script_frame >= 45) rig.glance_now[0] += twist;
		if (idling && rig.idle == IdleAircraft && rig.rotor_piece >= 0 && rig.rotor_piece < count && rig.rotor_axis >= 0 && rig.frame - rig.glance_script_frame >= 45) rig.rotor_now = idle_rotor(rig, a);
		chain_pieces(rig, body);
		// (FX-23: where its lights are now; on no piece: the unit's body)
		rig.lamps_drawn = !rig.lamps.empty();
		for (UnitRig::Lamp& lamp : rig.lamps) {
			const Transform3D& on = lamp.piece >= 0 && size_t(lamp.piece) < rig.pieces.size() ? rig.pieces[size_t(lamp.piece)].world : body;
			lamp.at = on.xform(lamp.d.off);
			lamp.far = lamp.d.kind == 1 ? on.xform(lamp.d.far) : (lamp.d.kind == 2 ? on.basis.xform(lamp.d.far).normalized() : Vector3());
		}
		rig.team[0] = rig.look[0]; rig.team[1] = rig.look[1]; rig.team[2] = rig.look[2];
		// (FX-22: where its engines are now)
		rig.jets_drawn = rig.jet_count > 0 && (rig.flying || (rig.jets_on_ground && rig.walk_speed > 0.3f));
		if (rig.jets_drawn) {
			rig.jet_back = -core.basis.get_column(2).normalized();
			for (int k = 0; k < rig.jet_count; ++k) {
				if (size_t(rig.jet_piece[k]) >= rig.pieces.size()) continue;
				const Transform3D& on = rig.pieces[size_t(rig.jet_piece[k])].world;
				rig.jet_at[k] = on.origin;
				// (BAR's flames point along their piece, back: its -z)
				const Vector3 way = on.basis.xform(Vector3(0, 0, -1));
				rig.jet_way[k] = rig.jets_tabled && way.length_squared() > 1e-6f ? way.normalized() : rig.jet_back;
			}
		}
		rig.heats_drawn = !rig.heats.empty();
		for (UnitRig::Lamp& heat : rig.heats) {
			const Transform3D& on = heat.piece >= 0 && size_t(heat.piece) < rig.pieces.size() ? rig.pieces[size_t(heat.piece)].world : body;
			heat.at = on.xform(heat.d.off);
			heat.far = heat.d.kind == 1 ? on.xform(heat.d.far) : (heat.d.kind == 2 ? on.basis.xform(heat.d.far).normalized() : Vector3());
		}
		if (rig_anim_.feet && rig.grid_known && !rig.legs.empty()) place_feet(rig, core);
		if (rig.skinned) write_skin(rig);
	}
	return written;
}

int64_t BarSimNative::apply_unit_rigs(double alpha) {
	const float a = std::clamp(float(alpha), 0.0f, 1.0f);
	const auto began = std::chrono::steady_clock::now();
	rig_swaying_ = 0;
	rig_bobbing_ = 0;
	rig_idling_ = 0;
	rig_glancing_ = 0;
	rig_walking_ = 0;
	rig_alpha_ = a;
	std::atomic<int64_t> written{0};
	rig_list_.clear();
	for (const auto& entry : rig_lists().all) {
		const UnitRig& rig = *entry.second;
		// (what has come to rest is as it was drawn)
		if (rig_sleep_ && !rig.body_moving && !rig.moving && !rig.stale && !rig.node_due && !rig.swaying && !(rig.bob != BobNone && rig.shown) && !(rig_motion_.life && rig.idle != IdleNone && rig.idle_level > 0 && rig.shown) && (rig.batched && rig.shown) == rig.drawn) continue;
		rig_list_.push_back(entry);
	}
	if (!rig_list_.empty()) ++rig_touches_;
	rig_run(rig_list_.size(), 16, 64, [&](size_t begin, size_t end) {
		int64_t mine = 0;
		for (size_t i = begin; i < end; ++i)
			if (rig_list_[i].second->batched) mine += apply_rig(*rig_list_[i].second, a, false);
		written += mine;
	});
	const auto shared = std::chrono::steady_clock::now();
	// (in the rigs' order, as it was: nodes are the main thread's)
	for (const auto& entry : rig_list_) {
		UnitRig& rig = *entry.second;
		if (!rig.batched) written += apply_rig(rig, a, true);
		if (rig.node_due) {
			rig.node_due = false;
			if (gdextension_interface::object_get_instance_from_id(rig.node) != nullptr) rig.body->set_transform(rig.node_to);
		}
		const bool drawn = rig.batched && rig.shown;
		if (rig.wrote) {
			if (rig.skinned) {
				skin_moved_ = skin_moved_ || drawn;
				if (drawn != rig.drawn)
					for (int skin : rig.skins) rig_skins_[size_t(skin)].dirty = true;
			} else {
				leave_batches(rig);
			}
			rig.stale = false;
			rig.wrote = false;
		}
		rig.drawn = drawn;
	}
	const auto done = std::chrono::steady_clock::now();
	rig_shared_usec_ += std::chrono::duration_cast<std::chrono::microseconds>(shared - began).count();
	rig_nodes_usec_ += std::chrono::duration_cast<std::chrono::microseconds>(done - shared).count();
	++rig_applies_;
	return written;
}

Array BarSimNative::take_unit_batches() {
	Array result;
	bool any = false;
	for (RigBatch& batch : rig_batches_) {
		batch.data.clear();
		any = any || batch.dirty;
	}
	if (!any) return result;
	for (const auto& entry : rigs_) {
		const UnitRig& rig = entry.second;
		if (!rig.batched || rig.skinned || !rig.drawn) continue;
		for (const RigPiece& piece : rig.pieces) {
			if (piece.batch < 0 || piece.visible == 0 || !rig_batches_[size_t(piece.batch)].dirty) continue;
			const Transform3D t = piece.world * piece.mesh_rel;
			std::vector<float>& data = rig_batches_[size_t(piece.batch)].data;
			for (int row = 0; row < 3; ++row) {
				data.push_back(t.basis.rows[row].x);
				data.push_back(t.basis.rows[row].y);
				data.push_back(t.basis.rows[row].z);
				data.push_back(t.origin[row]);
			}
		}
	}
	for (size_t index = 0; index < rig_batches_.size(); ++index) {
		RigBatch& batch = rig_batches_[index];
		if (!batch.dirty) continue;
		batch.dirty = false;
		if (batch.data.empty() && !batch.filled) continue;
		batch.filled = !batch.data.empty();
		const int64_t count = int64_t(batch.data.size() / 12);
		int64_t capacity = 4;
		while (capacity < count) capacity *= 2;
		PackedFloat32Array buffer;
		buffer.resize(capacity * 12);
		std::fill(buffer.ptrw(), buffer.ptrw() + capacity * 12, 0.0f);
		std::copy(batch.data.begin(), batch.data.end(), buffer.ptrw());
		Array row;
		row.push_back(int64_t(index));
		row.push_back(count);
		row.push_back(buffer);
		result.push_back(row);
	}
	return result;
}

PackedInt64Array BarSimNative::file_metadata(const String& path) {
	PackedInt64Array result;
#ifdef __APPLE__
	struct stat info;
	if (stat(path.utf8().get_data(), &info) == 0) {
		result.push_back(int64_t(info.st_flags));
		result.push_back(int64_t(info.st_size));
	}
#endif
	return result;
}

void BarSimNative::sync_unit_nodes(int64_t unit_id) {
	auto it = rigs_.find(int(unit_id));
	if (it == rigs_.end() || !it->second.batched) return;
	const UnitRig& rig = it->second;
	for (const RigPiece& piece : rig.pieces) {
		Node3D* pivot = Object::cast_to<Node3D>(ObjectDB::get_instance(piece.pivot));
		if (pivot != nullptr && piece.ever) pivot->set_transform(piece.written);
	}
	Node3D* root = Object::cast_to<Node3D>(ObjectDB::get_instance(rig.root));
	if (root != nullptr) {
		const float at = rig.body_applied < 0.0f ? 1.0f : rig.body_applied;
		const float yaw = float(Math::lerp_angle(rig.yaw_from, rig.yaw_to, at));
		const Quaternion turn = rig.turn_from.slerp(rig.turn_to, at);
		if (root->is_set_as_top_level()) root->set_transform(Transform3D(Basis(turn), rig.pos_from.lerp(rig.pos_to, at) + Basis(turn).xform(rig.root_rel.origin)));
		else root->set_transform(Transform3D(Basis(Quaternion(Vector3(0, 1, 0), yaw).inverse() * turn), root->get_position()));
	}
}

// What the rigs hold against the simulation: a rig sampled in this frame must hold
// where its unit is and how its pieces stand, whether it was looked at or left at rest.
void BarSimNative::verify_rigs(PackedStringArray& said) const {
	barsim::Sim& sim = *sim_.quiet();
	const auto say = [&](int id, const char* what) { if (said.size() < 32) said.push_back(vformat("rig of unit %d: %s", id, what)); };
	if (rig_sample_frame_ != sim.Frame()) return;
	for (const auto& entry : rigs_) {
		const UnitRig& rig = entry.second;
		const int id = entry.first;
		const barsim::Unit* u = sim.GetUnit(id);
		if (u == nullptr || size_t(id) >= unit_generations_.size() || unit_generations_[size_t(id)] != rig.generation) continue;
		if (rig.node != 0 && rig.body_known) {
			if (rig.pos_to != Vector3(u->pos.x, u->pos.y, u->pos.z) || rig.yaw_to != float(double(u->heading) * 3.14159265358979323846 / 32768.0)
			    || rig.raw_up != Vector3(u->updir.x, u->updir.y, u->updir.z) || rig.raw_front != Vector3(u->frontdir.x, u->frontdir.y, u->frontdir.z)) say(id, "where it is");
			const Node3D* node = Object::cast_to<Node3D>(ObjectDB::get_instance(rig.node));
			if (!rig.body_moving && node != nullptr && (rig.pos_from != rig.pos_to || node->get_position() != rig.pos_to)) say(id, "its node is elsewhere");
		}
		bool shown = true;
		for (const Plane& plane : rig_planes_) shown = shown && plane.distance_to(rig.pos_to) < RIG_MARGIN;
		shown = !rig.hidden && !rig.covered && (shown || rig_watched(rig.pos_to) != nullptr);
		if (shown != rig.shown) say(id, "whether it is seen");
		UnitRig probe;                     // (its own cover, worked out again)
		probe.icon_px = rig.icon_px; probe.extent = rig.extent; probe.body_known = rig.body_known; probe.pos_to = rig.pos_to; probe.covered = rig.covered; probe.cover = rig.cover;
		if (cover_rig(probe) || probe.covered != rig.covered) say(id, "its cover");
		if (rig.shadow_reach > 0.0f && rig.shadow_known && rig.shadow_ground != sim.GetMap().HeightReal(u->pos.x, u->pos.z)) say(id, "the ground under its shadow");
		const barsim::CUnitScript* script = sim.UnitScript(id);
		if (rig.frame != sim.Frame() || script == nullptr || script->localModel.pieces.size() != rig.pieces.size()) continue;
		for (size_t i = 0; i < rig.pieces.size(); ++i) {
			const RigPiece& piece = rig.pieces[i];
			const barsim::LocalModelPiece& source = script->localModel.pieces[i];
			if (piece.pos[0] != source.pos.x || piece.pos[1] != source.pos.y || piece.pos[2] != source.pos.z || piece.rot[0] != source.rot.x || piece.rot[1] != source.rot.y || piece.rot[2] != source.rot.z || piece.scale != source.scale) { say(id, "a piece"); break; }
			if (piece.mesh != 0 && piece.visible != int8_t(source.scriptSetVisible)) { say(id, "whether a piece shows"); break; }
			if (rig.calm && !rig.moving && piece.applied == 1.0f && piece.written != piece.to) { say(id, "what a piece was drawn at"); break; }
		}
		if (rig.skinned && rig.drawn && !rig.stale && !rig.moving && !rig.body_moving && rig.calm) {
			const float* texel = skin_texels_.data() + size_t(rig.block) * 4;
			for (const RigPiece& piece : rig.pieces) {
				if (piece.slot < 0 || piece.visible == 0) continue;
				const Transform3D at = piece.world * piece.mesh_rel;
				const float* row = texel + 4 + piece.slot * 12;
				if (row[3] != float(at.origin.x) || row[7] != float(at.origin.y) || row[11] != float(at.origin.z)) { say(id, "its texels"); break; }
			}
		}
	}
	if (shadows_taken_ == rig_touches_) {
		// (one that has moved since is drawn, and its shadow with it, in the next frame)
		const PackedFloat32Array now = unit_shadows();
		bool same = now.size() == shadows_kept_.size();
		int64_t at = 0;
		for (const auto& entry : rigs_) {
			if (!same || !entry.second.shadow_on_ground || !entry.second.shown) continue;
			if (!entry.second.body_moving) same = std::equal(now.ptr() + at, now.ptr() + at + 16, shadows_kept_.ptr() + at);
			at += 16;
		}
		if (!same) said.push_back("shadows");
	}
}

bool BarSimNative::spoil_rigs(const String& what) {
	for (auto& entry : rigs_) {
		UnitRig& rig = entry.second;
		// (a shadow is spoilt only where verify_rigs compares it: on a rig at rest, since
		// one on its way is drawn, and its shadow with it, in the next frame; its pieces
		// do not matter to it)
		if (what == "shadows") {
			if (shadows_taken_ == rig_touches_ && rig.body_known && !rig.body_moving && rig.shadow_on_ground && rig.shown) { rig.slope_x += 1.0f; return true; }
			continue;
		}
		if (!rig.body_known || !rig.calm) continue;
		if (what == "rig") { rig.pos_to.x += 1.0f; return true; }
		if (what == "seen") { rig.shown = !rig.shown; return true; }
		if (what == "cover") { rig.cover ^= 8; return true; }
		if (what == "ground" && rig.shadow_known && rig.shadow_reach > 0.0f) { rig.shadow_ground += 1.0f; return true; }
		if (what == "piece" && !rig.pieces.empty() && rig.frame == rig_sample_frame_) { rig.pieces[0].pos[0] += 1.0f; return true; }
		if (what == "texels" && rig.skinned && rig.drawn && !rig.stale && !rig.moving && !rig.body_moving) { for (int i = 4; i < 4 + rig.slots * 12; ++i) skin_texels_[size_t(rig.block) * 4 + size_t(i)] += 3.0f; return true; }
	}
	return false;
}

// An aircraft's engines in flight, as last drawn (FX-22, BAR's airjets): for each engine, where
// it is, which way is back, how wide its flame and how hard it burns (its speed).
PackedFloat32Array BarSimNative::unit_jets() const {
	PackedFloat32Array out;
	for (const auto& entry : rig_lists().jets) {
		const UnitRig& rig = *entry.second;
		if (!rig.jets_drawn || !rig.shown || rig.covered) continue;
		const float heat = std::clamp(rig.walk_speed / 5.0f, 0.15f, 1.0f);
		for (int k = 0; k < rig.jet_count; ++k) {
			const Vector3& at = rig.jet_at[k];
			const Vector3& way = rig.jet_way[k];
			const float* look = rig.jet_look[k];
			const float row[12] = {at.x, at.y, at.z, way.x, way.y, way.z, look[3], heat, look[0], look[1], look[2], look[4]};
			for (float v : row) out.push_back(v);
		}
	}
	return out;
}

// BAR's unit lights (FX-23): the table, by unit name. Units bound before keep theirs; each
// unit bound after finds its own (find_lamps).
int64_t BarSimNative::set_unit_light_defs(const Dictionary& units) {
	light_defs_.clear();
	int64_t count = 0;
	const Array names = units.keys();
	for (int64_t i = 0; i < names.size(); ++i) {
		const String name = names[i];
		const Array rows = units[name];
		std::vector<LightDef> defs;
		for (int64_t j = 0; j < rows.size(); ++j) {
			const Array r = rows[j];
			if (r.size() < 18) continue;
			LightDef d;
			d.kind = int(r[0]);
			d.piece = String(r[1]).to_lower().utf8().get_data();
			d.off = Vector3(float(r[2]), float(r[3]), float(r[4]));
			d.radius = float(r[5]);
			for (int k = 0; k < 4; ++k) d.color[k] = float(r[6 + k]);
			for (int k = 0; k < 3; ++k) d.color2[k] = float(r[10 + k]);
			d.colortime = float(r[13]);
			d.far = Vector3(float(r[14]), float(r[15]), float(r[16]));
			d.theta = float(r[17]);
			defs.push_back(d);
		}
		count += int64_t(defs.size());
		light_defs_[name.utf8().get_data()] = std::move(defs);
	}
	rebind_unit_fx();
	return count;
}

// Which of its lights are on which of its pieces (an unknown piece: its body).
void BarSimNative::find_lamps(UnitRig& rig, const std::string& def_name, const barsim::ModelDef* def) const {
	rig.lamps.clear();
	const auto found = light_defs_.find(def_name);
	if (found == light_defs_.end()) return;
	for (const LightDef& d : found->second) {
		UnitRig::Lamp lamp;
		lamp.d = d;
		if (def != nullptr && def->pieces.size() == rig.pieces.size())
			for (size_t i = 0; i < def->pieces.size(); ++i)
				if (lower_name(def->pieces[i].name) == d.piece) { lamp.piece = int(i); break; }
		rig.lamps.push_back(lamp);
	}
}

// A light's colour and strength now, as BAR's deferred_lights_gl4.vert does for unit lights:
// the team's for a colour below 0; a point light's colortime over 0.5 swings it to color2 and
// back every colortime frames, at -1 or below it breathes with the unit (its id's phase).
void BarSimNative::lamp_colour(const UnitRig& rig, int id, const LightDef& d, double now, float out[4]) const {
	float c[3] = {d.color[0], d.color[1], d.color[2]};
	float c2[3] = {d.color2[0], d.color2[1], d.color2[2]};
	if (c[0] < -0.01f || c[1] < -0.01f || c[2] < -0.01f) for (int k = 0; k < 3; ++k) c[k] = rig.team[k];
	if (c2[0] < -99.0f || c2[1] < -99.0f || c2[2] < -99.0f) for (int k = 0; k < 3; ++k) c2[k] = rig.team[k];
	if (d.kind == 0) {
		if (d.colortime > 0.5f) {
			const float m = float(std::cos(now * 6.2831853 / double(d.colortime))) * 0.5f + 0.5f;
			for (int k = 0; k < 3; ++k) c[k] = c2[k] + (c[k] - c2[k]) * m;
		} else if (d.colortime <= -1.0f) {
			const float self = std::max(-0.2f, float(std::sin(now * 2.0 / 30.0 + double(id) * 0.1))) + 0.2f;
			const float m = 1.0f + (self - 1.0f) * (-1.0f / d.colortime);
			for (int k = 0; k < 3; ++k) c[k] = c2[k] + (c[k] - c2[k]) * m;
		}
	}
	for (int k = 0; k < 3; ++k) out[k] = std::max(c[k], 0.0f);
	out[3] = std::max(d.color[3], 0.0f);
}

// Every drawn unit's lamps, for a MultiMesh with colours: 12 floats of transform (its basis'
// first column: size, kind, theta; second: a cone's direction or a beam's far end; origin:
// the light) and 4 of colour (rgb times its strength, 1).
PackedFloat32Array BarSimNative::unit_lamps(double now_frames) const {
	// (gathered in a buffer kept between frames, handed over in one copy: 16 push_backs a
	// lamp cost more than the lamps)
	static thread_local std::vector<float> rows;
	rows.clear();
	for (const auto& entry : rig_lists().lit) {
		const UnitRig& rig = *entry.second;
		if (!rig.lamps_drawn || !rig.shown || rig.covered) continue;
		for (const UnitRig::Lamp& lamp : rig.lamps) {
			float col[4];
			lamp_colour(rig, entry.first, lamp.d, now_frames, col);
			if (col[3] <= 0.001f || col[0] + col[1] + col[2] <= 0.001f) continue;
			const float size = lamp.d.kind == 1 ? std::clamp(lamp.d.radius * 0.5f, 0.6f, 10.0f) : std::clamp(lamp.d.radius * 0.28f, 0.6f, 9.0f);
			const float row[16] = {size, lamp.far.x, 0.0f, lamp.at.x,
			                       float(lamp.d.kind), lamp.far.y, 0.0f, lamp.at.y,
			                       lamp.d.theta, lamp.far.z, 0.0f, lamp.at.z,
			                       col[0] * col[3], col[1] * col[3], col[2] * col[3], 1.0f};
			rows.insert(rows.end(), row, row + 16);
		}
	}
	PackedFloat32Array out;
	out.resize(int64_t(rows.size()));
	if (!rows.empty()) std::memcpy(out.ptrw(), rows.data(), rows.size() * sizeof(float));
	return out;
}

// The `most` strongest lights near `at` (strength times reach over the distance), each 14
// floats: x y z, r g b, strength, radius, kind, a cone's direction (3), theta, the unit's id.
PackedFloat32Array BarSimNative::unit_lights_near(const Vector3& at, int64_t most, double now_frames) const {
	struct Pick { float score; int id; const UnitRig* rig; const UnitRig::Lamp* lamp; };
	std::vector<Pick> picks;
	for (const auto& entry : rig_lists().lit) {
		const UnitRig& rig = *entry.second;
		if (!rig.lamps_drawn || !rig.shown || rig.covered) continue;
		for (const UnitRig::Lamp& lamp : rig.lamps) {
			if (lamp.d.kind == 1 || lamp.d.radius < 14.0f) continue;   // (beams and little lamps: their glow is enough)
			const float away = std::max(lamp.at.distance_to(at), 1.0f);
			picks.push_back({std::max(lamp.d.color[3], 0.0f) * lamp.d.radius / away, entry.first, &rig, &lamp});
		}
	}
	const size_t keep = std::min(picks.size(), size_t(std::max<int64_t>(most, 0)));
	std::partial_sort(picks.begin(), picks.begin() + keep, picks.end(), [](const Pick& a, const Pick& b) { return a.score > b.score; });
	PackedFloat32Array out;
	for (size_t i = 0; i < keep; ++i) {
		float col[4];
		lamp_colour(*picks[i].rig, picks[i].id, picks[i].lamp->d, now_frames, col);
		const UnitRig::Lamp& l = *picks[i].lamp;
		const float row[14] = {l.at.x, l.at.y, l.at.z, col[0], col[1], col[2], col[3], l.d.radius, float(l.d.kind), l.far.x, l.far.y, l.far.z, l.d.theta, float(picks[i].id)};
		for (float v : row) out.push_back(v);
	}
	return out;
}

// BAR's engine flames (FX-25: luaui/configs/airjet_effects.lua), by unit name.
int64_t BarSimNative::set_unit_airjet_defs(const Dictionary& airjets) {
	jet_defs_.clear();
	int64_t count = 0;
	const Array names = airjets.keys();
	for (int64_t i = 0; i < names.size(); ++i) {
		const String name = names[i];
		const Array rows = airjets[name];
		std::vector<JetDef> defs;
		for (int64_t j = 0; j < rows.size(); ++j) {
			const Array r = rows[j];
			if (r.size() < 6) continue;
			JetDef d;
			d.piece = String(r[0]).to_lower().utf8().get_data();
			for (int k = 0; k < 5; ++k) d.look[k] = float(r[1 + k]);
			defs.push_back(d);
		}
		count += int64_t(defs.size());
		jet_defs_[name.utf8().get_data()] = std::move(defs);
	}
	rebind_unit_fx();
	return count;
}

// BAR's unit heat shimmer (FX-25: luaui/configs/distortiongl4config.lua), by unit name: as the
// lights, colour standing for strength, scale and falloff.
int64_t BarSimNative::set_unit_heat_defs(const Dictionary& distortions) {
	heat_defs_.clear();
	int64_t count = 0;
	const Array names = distortions.keys();
	for (int64_t i = 0; i < names.size(); ++i) {
		const String name = names[i];
		const Array rows = distortions[name];
		std::vector<LightDef> defs;
		for (int64_t j = 0; j < rows.size(); ++j) {
			const Array r = rows[j];
			if (r.size() < 14) continue;
			LightDef d;
			d.kind = int(r[0]);
			d.piece = String(r[1]).to_lower().utf8().get_data();
			d.off = Vector3(float(r[2]), float(r[3]), float(r[4]));
			d.radius = float(r[5]);
			d.color[0] = float(r[6]); d.color[1] = float(r[7]); d.color[2] = float(r[8]); d.color[3] = 1.0f;
			d.far = Vector3(float(r[10]), float(r[11]), float(r[12]));
			d.theta = float(r[13]);
			defs.push_back(d);
		}
		count += int64_t(defs.size());
		heat_defs_[name.utf8().get_data()] = std::move(defs);
	}
	rebind_unit_fx();
	return count;
}

// Who is bound already finds its lights, flames and shimmer anew.
void BarSimNative::rebind_unit_fx() {
	if (!sim_) return;
	ahead_.Settle();
	for (auto& entry : rigs_) {
		const barsim::Unit* u = sim_->GetUnit(entry.first);
		const barsim::CUnitScript* script = sim_->UnitScript(entry.first);
		if (u == nullptr || script == nullptr || entry.second.pieces.empty()) continue;
		const std::string name = u->def != nullptr ? u->def->name : std::string();
		find_lamps(entry.second, name, script->localModel.def);
		find_jets(entry.second, name, script->localModel.def);
		entry.second.jets_on_ground = entry.second.jets_tabled && u->def != nullptr && !u->def->canFly;
		entry.second.stale = true;
	}
	rigs_changed_ = true;
}

// An aircraft's engines: BAR's own where its table has the unit (and a ground unit there burns
// while it moves), else its thrust pieces, else its jet pieces, a flame of the unit's size.
// And its heat shimmer, by BAR's table.
void BarSimNative::find_jets(UnitRig& rig, const std::string& def_name, const barsim::ModelDef* def) const {
	rig.jet_count = 0;
	rig.jets_tabled = false;
	rig.jets_on_ground = false;
	rig.heats.clear();
	if (def == nullptr || def->pieces.size() != rig.pieces.size()) return;
	const std::vector<barsim::ModelPieceDef>& pieces = def->pieces;
	const auto heat = heat_defs_.find(def_name);
	if (heat != heat_defs_.end())
		for (const LightDef& d : heat->second) {
			UnitRig::Lamp lamp;
			lamp.d = d;
			for (size_t i = 0; i < pieces.size(); ++i)
				if (lower_name(pieces[i].name) == d.piece) { lamp.piece = int(i); break; }
			rig.heats.push_back(lamp);
		}
	const auto found = jet_defs_.find(def_name);
	if (found != jet_defs_.end()) {
		for (const JetDef& d : found->second) {
			if (rig.jet_count >= 6) break;
			for (size_t i = 0; i < pieces.size(); ++i)
				if (lower_name(pieces[i].name) == d.piece) {
					rig.jet_piece[rig.jet_count] = int8_t(i);
					for (int k = 0; k < 5; ++k) rig.jet_look[rig.jet_count][k] = d.look[k];
					++rig.jet_count;
					break;
				}
		}
		rig.jets_tabled = rig.jet_count > 0;
		if (rig.jets_tabled) return;
	}
	for (const char* stem : {"thrust", "jet"}) {
		for (size_t i = 1; i < pieces.size() && rig.jet_count < 6; ++i)
			if (lower_name(pieces[i].name).rfind(stem, 0) == 0) {
				const int k = rig.jet_count++;
				rig.jet_piece[k] = int8_t(i);
				const float width = std::clamp(rig.extent * 0.055f, 1.6f, 7.0f);
				const float look[5] = {0.7f, 0.4f, 0.1f, width, width * 7.0f};
				for (int j = 0; j < 5; ++j) rig.jet_look[k][j] = look[j];
			}
		if (rig.jet_count > 0) break;
	}
}

// Each drawn unit's heat shimmer: 12 floats of transform (radius, kind, theta | a cone's way or a
// beam's far end | the place) and 4 of strength, scale, falloff, 1.
PackedFloat32Array BarSimNative::unit_heat() const {
	PackedFloat32Array out;
	for (const auto& entry : rig_lists().hot) {
		const UnitRig& rig = *entry.second;
		if (!rig.heats_drawn || !rig.shown || rig.covered) continue;
		for (const UnitRig::Lamp& h : rig.heats) {
			const float row[16] = {h.d.radius, h.far.x, 0.0f, h.at.x,
			                       float(h.d.kind), h.far.y, 0.0f, h.at.y,
			                       h.d.theta, h.far.z, 0.0f, h.at.z,
			                       h.d.color[0], h.d.color[1], h.d.color[2], 1.0f};
			for (float v : row) out.push_back(v);
		}
	}
	return out;
}

// Where a unit's named piece (and a point on it) was last drawn (FX-26); its body for a name it
// has not; empty when it is not drawn.
PackedFloat32Array BarSimNative::unit_piece_point(int64_t unit_id, const String& piece, const Vector3& off) const {
	PackedFloat32Array out;
	const auto it = rigs_.find(int(unit_id));
	if (it == rigs_.end() || !sim_) return out;
	const UnitRig& rig = it->second;
	if (!rig.batched || !rig.shown || rig.covered || rig.pieces.empty()) return out;
	const barsim::CUnitScript* script = sim_.quiet()->UnitScript(int(unit_id));
	const barsim::ModelDef* def = script != nullptr ? script->localModel.def : nullptr;
	const std::string want = piece.to_lower().utf8().get_data();
	int at = 0;
	if (def != nullptr && def->pieces.size() == rig.pieces.size())
		for (size_t i = 0; i < def->pieces.size(); ++i)
			if (lower_name(def->pieces[i].name) == want) { at = int(i); break; }
	const Vector3 p = rig.pieces[size_t(at)].world.xform(off);
	out.push_back(p.x); out.push_back(p.y); out.push_back(p.z);
	return out;
}

}  // namespace godot
