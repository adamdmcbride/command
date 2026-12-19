// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Levelling the ground under a structure while it is being built: Recoil's
// CBuilder::UpdateTerraform (the Terraform_Building case), AssistTerraform,
// CalculateBuildTerraformCost, CReadMap::AddHeight and
// CBasicMapDamage::RecalcArea.
//
// As in Recoil a height change reaches ground heights (CGround::GetHeightReal,
// which units stand on) at once, and everything derived from the heightmap
// (square heights, normals, slopes, the pathfinder's quad trees) only when
// RecalcArea runs: on the builder's slow update while it terraforms and when
// it stops. RecalcArea does nothing unless a height changed since the last
// frame divisible by 30 (Recoil's hmUpdated flag is cleared there).
//
// Not ported: restoring terrain (Terraform_Restore), the smooth ground mesh,
// line of sight, explosions deforming terrain.
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

// CReadMap::AddHeight
void Sim::AddHeight(int idx, float amount) {
	float& heightRef = map_.corner[size_t(idx)];
	const float newHeight = heightRef * 1.0f + amount;
	if (newHeight != heightRef) {
		heightMapUpdated_ = true;
		// digest of every change, so the state hash sees the terrain
		heightMapEdits_ = (heightMapEdits_ ^ uint64_t(uint32_t(idx))) * 1099511628211ull;
		heightMapEdits_ = (heightMapEdits_ ^ uint64_t(HashBits(newHeight))) * 1099511628211ull;
	}
	heightRef = newHeight;
}

// CReadMap::SetHeight
void Sim::SetHeight(int idx, float height) {
	AddHeight(idx, height - map_.corner[size_t(idx)]);
	map_.corner[size_t(idx)] = height;
}

// CUnitLoader::FlattenGround: what a unit created with the engine's
// flattenGround option (the /give cheat, Spring.CreateUnit) does to the
// ground under it: the corners of its footprint are set to its build height
// at once. A builder levels gradually instead (UpdateTerraform).
bool Sim::FlattenGround(int unitId) {
	Unit* unit = Find(unitId);
	if (unit == nullptr) return false;
	const UnitDef& unitDef = *unit->def;

	if (!unitDef.levelGround) return false;
	if (!unitDef.isImmobile || unit->moveDef != nullptr) return false;
	if (unitDef.floatOnWater && unit->pos.y <= 0.0f) return false;

	BuildInfo bi;
	bi.def = &unitDef;
	bi.pos = unit->pos;
	bi.buildFacing = unit->buildFacing;
	bi.pos = Pos2BuildPos(bi);

	const float hss = 0.5f * float(SQUARE_SIZE);
	const int tx1 = ToInt(std::max(0.0f, (bi.pos.x - (float(bi.GetXSize()) * hss)) / float(SQUARE_SIZE)));
	const int tz1 = ToInt(std::max(0.0f, (bi.pos.z - (float(bi.GetZSize()) * hss)) / float(SQUARE_SIZE)));
	const int tx2 = std::min(map_.mapx, tx1 + bi.GetXSize());
	const int tz2 = std::min(map_.mapy, tz1 + bi.GetZSize());

	for (int z = tz1; z <= tz2; z++) {
		for (int x = tx1; x <= tx2; x++) {
			SetHeight(z * (map_.mapx + 1) + x, bi.pos.y);
		}
	}

	RecalcArea(tx1, tx2, tz1, tz2);
	return true;
}

// CStaticMoveType::SlowUpdate for one structure, now: it stands on the
// ground under it (a structure does this on each of its slow updates).
bool Sim::SettleStructure(int unitId) {
	Unit* u = Find(unitId);
	if (u == nullptr || u->moveDef != nullptr) return false;
	StaticMoveTypeSlowUpdate(*u);
	return true;
}

// CBasicMapDamage::RecalcArea
void Sim::RecalcArea(int x1, int x2, int y1, int y2) {
	SettleTargeting();
	if (!heightMapUpdated_) return;

	x1 = std::max(x1, 0); x2 = std::clamp(x2, x1, map_.mapx);
	y1 = std::max(y1, 0); y2 = std::clamp(y2, y1, map_.mapy);

	// do not bother with zero-area updates
	if ((x2 - x1) * (y2 - y1) <= 0) return;

	map_.UpdateHeightMapSynced(x1, y1, x2, y2);
	// smoothGround.MapChanged
	smoothGround_.MapChanged(x1, y1, x2, y2, frame_);
	// losHandler->UpdateHeightMapSynced (unit_los.cpp): sight over changed
	// ground is redone two seconds later. (Recoil calls it after the features
	// and the smooth mesh; neither reads what it changes.)
	LosUpdateHeightMapSynced(x1, y1, x2, y2);

	// featureHandler.TerrainChanged: the features of the quads the rectangle
	// touches go back into the update queue; from the next feature update
	// they are lifted onto ground that rose and fall to ground that sank
	{
		const float qs = float(quadSize_);
		const int minX = std::clamp(ToInt(float(x1 * SQUARE_SIZE) / qs), 0, numQuadsX_ - 1);
		const int minZ = std::clamp(ToInt(float(y1 * SQUARE_SIZE) / qs), 0, numQuadsZ_ - 1);
		const int maxX = std::clamp(ToInt(float(x2 * SQUARE_SIZE) / qs), 0, numQuadsX_ - 1);
		const int maxZ = std::clamp(ToInt(float(y2 * SQUARE_SIZE) / qs), 0, numQuadsZ_ - 1);
		for (int z = minZ; z <= maxZ; ++z) {
			for (int x = minX; x <= maxX; ++x) {
				for (const int fid : quadFeatures_[size_t(z * numQuadsX_ + x)]) {
					Feature* f = FindFeature(fid);
					if (f != nullptr) SetFeatureUpdateable(*f);
				}
			}
		}
	}

	pathLayers_.TerrainChange(x1, y1, x2, y2);
}

float Sim::CalculateBuildTerraformCost(const Unit& u, const BuildInfo& buildInfo) const {
	const BuilderState& b = u.builder;
	const Vec3& buildPos = buildInfo.pos;

	float tcost = 0.0f;
	const std::vector<float>& curHeightMap = map_.corner;
	const std::vector<float>& orgHeightMap = map_.originalCorner;
	const int mapxp1 = map_.mapx + 1;

	for (int z = b.tz1; z <= b.tz2; z++) {
		for (int x = b.tx1; x <= b.tx2; x++) {
			const size_t idx = size_t(z * mapxp1 + x);
			const float delta = buildPos.y - curHeightMap[idx];
			float cost;
			if (delta > 0) {
				cost = std::max(3.0f, curHeightMap[idx] - orgHeightMap[idx] + delta * 0.5f);
			} else {
				cost = std::max(3.0f, orgHeightMap[idx] - curHeightMap[idx] - delta * 0.5f);
			}
			tcost += Fabs(delta) * cost;
		}
	}

	return tcost;
}

bool Sim::UpdateTerraform(Unit& u) {
	BuilderState& b = u.builder;
	Unit* curBuildee = Find(b.curBuild);

	if (!b.terraforming || !InBuildStance(u)) return false;

	const std::vector<float>& heightmap = map_.corner;
	const int mapxp1 = map_.mapx + 1;
	float terraformScale = 0.1f;

	const auto SmoothBorders = [&]() {
		constexpr int R = TERRA_SMOOTHING_RADIUS;
		const int tx1 = b.tx1, tx2 = b.tx2, tz1 = b.tz1, tz2 = b.tz2;
		// smooth the x-borders
		for (int z = tz1; z <= tz2; z++) {
			for (int x = 1; x <= R; x++) {
				if (tx1 - R >= 0) {
					const float ch3 = heightmap[size_t(z * mapxp1 + tx1)];
					const float ch = heightmap[size_t(z * mapxp1 + tx1 - x)];
					const float ch2 = heightmap[size_t(z * mapxp1 + tx1 - R)];
					const float amount = ((ch3 * float(R - x) + ch2 * float(x)) / float(R) - ch) * terraformScale;

					AddHeight(z * mapxp1 + tx1 - x, amount);
				}
				if (tx2 + R < map_.mapx) {
					const float ch3 = heightmap[size_t(z * mapxp1 + tx2)];
					const float ch = heightmap[size_t(z * mapxp1 + tx2 + x)];
					const float ch2 = heightmap[size_t(z * mapxp1 + tx2 + R)];
					const float amount = ((ch3 * float(R - x) + ch2 * float(x)) / float(R) - ch) * terraformScale;

					AddHeight(z * mapxp1 + tx2 + x, amount);
				}
			}
		}

		// smooth the z-borders
		for (int z = 1; z <= R; z++) {
			for (int x = tx1; x <= tx2; x++) {
				if ((tz1 - R) >= 0) {
					const float ch3 = heightmap[size_t((tz1) * mapxp1 + x)];
					const float ch = heightmap[size_t((tz1 - z) * mapxp1 + x)];
					const float ch2 = heightmap[size_t((tz1 - R) * mapxp1 + x)];
					const float adjust = ((ch3 * float(R - z) + ch2 * float(z)) / float(R) - ch) * terraformScale;

					AddHeight((tz1 - z) * mapxp1 + x, adjust);
				}
				if ((tz2 + R) < map_.mapy) {
					const float ch3 = heightmap[size_t((tz2) * mapxp1 + x)];
					const float ch = heightmap[size_t((tz2 + z) * mapxp1 + x)];
					const float ch2 = heightmap[size_t((tz2 + R) * mapxp1 + x)];
					const float adjust = ((ch3 * float(R - z) + ch2 * float(z)) / float(R) - ch) * terraformScale;

					AddHeight((tz2 + z) * mapxp1 + x, adjust);
				}
			}
		}
	};

	// Terraform_Building
	if (curBuildee != nullptr) {
		if (curBuildee->terraformLeft <= 0.0f)
			terraformScale = 0.0f;
		else
			terraformScale = (b.terraformSpeed + b.terraformHelp) / curBuildee->terraformLeft;

		curBuildee->terraformLeft -= (b.terraformSpeed + b.terraformHelp);

		b.terraformHelp = 0.0f;
		terraformScale = std::min(terraformScale, 1.0f);

		// prevent building from timing out while terraforming for it
		UnitAddBuildPower(*curBuildee, u, 0.0f);

		for (int z = b.tz1; z <= b.tz2; z++) {
			for (int x = b.tx1; x <= b.tx2; x++) {
				const int idx = z * mapxp1 + x;

				AddHeight(idx, (curBuildee->pos.y - heightmap[size_t(idx)]) * terraformScale);
			}
		}
		SmoothBorders();

		if (curBuildee->terraformLeft <= 0.0f) {
			b.terraforming = false;
			curBuildee->groundLevelled = true;
			// (eventHandler.TerraformComplete: no gadget stops the build)
		}
	}

	// Terraform_Restore
	if (b.restoring) {
		terraformScale = (b.myTerraformLeft <= 0.0f) ? 0.0f : (b.terraformSpeed + b.terraformHelp) / b.myTerraformLeft;
		b.myTerraformLeft -= (b.terraformSpeed + b.terraformHelp);
		b.terraformHelp = 0.0f;
		terraformScale = std::min(terraformScale, 1.0f);

		const std::vector<float>& original = map_.originalCorner.empty() ? map_.corner : map_.originalCorner;
		for (int z = b.tz1; z <= b.tz2; z++) {
			for (int x = b.tx1; x <= b.tx2; x++) {
				const size_t idx = size_t(z * mapxp1 + x);
				AddHeight(int(idx), (original[idx] - heightmap[idx]) * terraformScale);
			}
		}
		SmoothBorders();

		if (b.myTerraformLeft <= 0.0f) {
			b.terraforming = false;
			StopBuild(u);
		}
	}

	ScriptDecloak(u, (curBuildee != nullptr) ? curBuildee->id : -1, -1);
	CreateNanoParticle(u);
	return true;
}

bool Sim::AssistTerraform(Unit& u) {
	BuilderState& b = u.builder;
	Unit* helpTerraformee = Find(b.helpTerraform);

	if (helpTerraformee == nullptr || !InBuildStance(u)) return false;

	if (!helpTerraformee->builder.terraforming) {
		// delete our helpTerraform dependence
		StopBuild(u, true);
		return true;
	}

	ScriptDecloak(u, helpTerraformee->id, -1);

	helpTerraformee->builder.terraformHelp += b.terraformSpeed;
	CreateNanoParticle(u);
	return true;
}

}  // namespace barsim
