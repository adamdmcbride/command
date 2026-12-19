// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// Metal extraction: Recoil's CMetalMap (rts/Map/MetalMap.cpp) and
// CExtractorBuilding (rts/Sim/Units/UnitTypes/ExtractorBuilding.cpp).
//
// An activated extractor claims every metal square whose centre lies within
// its range, down to its extraction depth. A square already claimed that
// deep by another extractor yields nothing more, so two extractors on one
// spot do not double the income; when one of them goes, its neighbours
// (extractors with an overlapping range) claim again.
#include "barsim/sim.h"

#include <algorithm>

namespace barsim {

void MetalMap::Init(int sizeX, int sizeZ, std::vector<float> amounts) {
	sizeX_ = std::max(0, sizeX);
	sizeZ_ = std::max(0, sizeZ);
	const size_t count = size_t(sizeX_) * size_t(sizeZ_);
	extractionMap_.assign(count, 0.0f);
	distributionMap_ = std::move(amounts);
	distributionMap_.resize(count, 0.0f);
}

float MetalMap::GetMetalAmount(int x, int z) const {
	if (distributionMap_.empty()) return 0.0f;
	x = std::clamp(x, 0, sizeX_ - 1);
	z = std::clamp(z, 0, sizeZ_ - 1);
	return distributionMap_[size_t(z) * size_t(sizeX_) + size_t(x)];
}

// CMetalMap::SetMetalAmount: Recoil stores a byte per square,
// clamp(int(m / metalScale), 0, 255), and hands back byte * metalScale.
void MetalMap::SetMetalAmount(int x, int z, float m) {
	if (distributionMap_.empty()) return;
	x = std::clamp(x, 0, sizeX_ - 1);
	z = std::clamp(z, 0, sizeZ_ - 1);
	float& square = distributionMap_[size_t(z) * size_t(sizeX_) + size_t(x)];
	if (!hasScale_) {
		// the map's scale is not known: the amount as given
		square = std::max(0.0f, m);
		return;
	}
	const int steps = (metalScale_ == 0.0f) ? 0 : std::clamp(ToInt(m / metalScale_), 0, 255);
	square = float(steps) * metalScale_;
}

float MetalMap::RequestExtraction(int x, int z, float toDepth) {
	if (extractionMap_.empty()) return 0.0f;
	x = std::clamp(x, 0, sizeX_ - 1);
	z = std::clamp(z, 0, sizeZ_ - 1);

	const float current = extractionMap_[size_t(z) * size_t(sizeX_) + size_t(x)];

	if (toDepth <= current) return 0.0f;

	const float available = toDepth - current;

	extractionMap_[size_t(z) * size_t(sizeX_) + size_t(x)] = toDepth;

	return available;
}

void MetalMap::RemoveExtraction(int x, int z, float depth) {
	if (extractionMap_.empty()) return;
	x = std::clamp(x, 0, sizeX_ - 1);
	z = std::clamp(z, 0, sizeZ_ - 1);

	extractionMap_[size_t(z) * size_t(sizeX_) + size_t(x)] -= depth;
}

float MetalMap::GetMetalExtraction(int x, int z) const {
	if (extractionMap_.empty()) return 0.0f;
	x = std::clamp(x, 0, sizeX_ - 1);
	z = std::clamp(z, 0, sizeZ_ - 1);
	return extractionMap_[size_t(z) * size_t(sizeX_) + size_t(x)];
}

bool Sim::SetMetalMap(std::vector<float> amounts) {
	if (!ready_ || !active_.empty()) return false;
	if (amounts.size() != size_t(map_.hmapx) * size_t(map_.hmapy)) return false;
	metalMap_.Init(map_.hmapx, map_.hmapy, std::move(amounts));
	return true;
}

void Sim::SetMetalAmount(int x, int z, float amount) {
	metalMap_.SetMetalAmount(x, z, amount);
	// the metal map itself is not walked by the state hash; its edits are
	// (the amount as it now stands: rounded down to the map's steps)
	const uint32_t parts[3] = {uint32_t(x), uint32_t(z), HashBits(metalMap_.GetMetalAmount(x, z))};
	for (const uint32_t part : parts) {
		metalMapEdits_ ^= part;
		metalMapEdits_ *= 1099511628211ull;
	}
}

// UnitDef::extractRange is the map's extractor radius for anything that
// extracts metal, 0 otherwise.
float Sim::ExtractRangeOf(const UnitDef& ud) const {
	if (rules_.extractorRadius >= 0.0f) return rules_.extractorRadius * float(int(ud.extractsMetal > 0.0f));
	return ud.extractRange;
}

// CQuadField::GetUnits: every unit in the grid cells the circle touches (not
// only those inside the circle), each once, in cell order.
void Sim::GetUnitsInQuads(const Vec3& pos, float radius, std::vector<int>& out) {
	out.clear();
	GetQuads(pos, radius, quadScratch_);
	const uint32_t stamp = ++queryStamp_;
	for (const int qi : quadScratch_) {
		for (const int id : quadUnits_[size_t(qi)]) {
			Unit& o = units_[size_t(id)];
			if (o.queryStamp == stamp) continue;
			o.queryStamp = stamp;
			out.push_back(id);
		}
	}
}

void Sim::ExtractionRateChanged(const Unit& u) {
	if (CUnitScript* script = scripts_.GetScript(u.id)) script->ExtractionRateChanged(u.eco.metalExtract);
}

// resets the metalMap and notifies the neighbours
void Sim::ResetExtraction(Unit& u) {
	UnitEconomy& e = u.eco;
	e.metalExtract = 0;
	// script->ExtractionRateChanged, in the three places Recoil calls it: the spin
	// of an extractor
	ExtractionRateChanged(u);

	// undo the extraction-area
	for (const MetalSquareOfControl& sq : e.metalAreaOfControl) {
		metalMap_.RemoveExtraction(sq.x, sq.z, sq.extractionDepth);
	}

	e.metalAreaOfControl.clear();

	// tell the neighbours (if any) to take it over
	for (const int ngbId : e.neighbours) {
		Unit* ngb = Find(ngbId);
		if (ngb == nullptr) continue;
		RemoveNeighbour(*ngb, u.id);
		ReCalculateMetalExtraction(*ngb);
	}
	e.neighbours.clear();
}

// determine if two extraction areas overlap (circle vs. circle)
bool Sim::IsNeighbour(const Unit& u, const Unit& other) const {
	return (u.pos.SqDistance2D(other.pos) < Square(u.eco.extractionRange + other.eco.extractionRange));
}

// sets the range of extraction for this extractor, also finds overlapping neighbours
void Sim::SetExtractionRangeAndDepth(Unit& u, float range, float depth) {
	UnitEconomy& e = u.eco;
	e.extractionRange = std::max(range, 0.001f);
	e.extractionDepth = std::max(depth, 0.0f);
	maxExtractionRange_ = std::max(e.extractionRange, maxExtractionRange_);

	// find any neighbouring extractors
	GetUnitsInQuads(u.pos, e.extractionRange + maxExtractionRange_, extractorScratch_);

	for (const int id : extractorScratch_) {
		if (id == u.id) continue;
		Unit& eb = units_[size_t(id)];
		if (!eb.eco.isExtractor) continue;

		if (!IsNeighbour(u, eb)) continue;

		AddNeighbour(u, eb.id);
		AddNeighbour(eb, u.id);
	}

	// when deactivated metalExtract is always 0
	if (!u.activated) return;

	// calculate this extractor's area of control and metalExtract amount
	e.metalExtract = 0;

	const int xBegin = std::max(0, ToInt((u.pos.x - e.extractionRange) / METAL_MAP_SQUARE_SIZE));
	const int xEnd = std::min(map_.mapx / 2 - 1, ToInt((u.pos.x + e.extractionRange) / METAL_MAP_SQUARE_SIZE));
	const int zBegin = std::max(0, ToInt((u.pos.z - e.extractionRange) / METAL_MAP_SQUARE_SIZE));
	const int zEnd = std::min(map_.mapy / 2 - 1, ToInt((u.pos.z + e.extractionRange) / METAL_MAP_SQUARE_SIZE));

	// go through the whole (x, z)-square
	for (int x = xBegin; x <= xEnd; x++) {
		for (int z = zBegin; z <= zEnd; z++) {
			// center of metalsquare at (x, z)
			const Vec3 msqrPos((float(x) + 0.5f) * METAL_MAP_SQUARE_SIZE, u.pos.y, (float(z) + 0.5f) * METAL_MAP_SQUARE_SIZE);
			const float sqrCenterDistance = msqrPos.SqDistance2D(u.pos);

			if (sqrCenterDistance < Square(e.extractionRange)) {
				MetalSquareOfControl msqr;
				msqr.x = x;
				msqr.z = z;
				// extraction is done in a cylinder of height <depth>
				msqr.extractionDepth = metalMap_.RequestExtraction(x, z, depth);
				e.metalAreaOfControl.push_back(msqr);
				e.metalExtract += msqr.extractionDepth * metalMap_.GetMetalAmount(msqr.x, msqr.z);
			}
		}
	}
	ExtractionRateChanged(u);
}

void Sim::AddNeighbour(Unit& u, int neighbourId) {
	std::vector<int>& n = u.eco.neighbours;
	if (std::find(n.begin(), n.end(), neighbourId) == n.end()) n.push_back(neighbourId);
}

void Sim::RemoveNeighbour(Unit& u, int neighbourId) {
	std::vector<int>& n = u.eco.neighbours;
	const auto it = std::find(n.begin(), n.end(), neighbourId);
	if (it == n.end()) return;
	*it = n.back();          // swap with the last, as Recoil's VectorErase does
	n.pop_back();
}

// recalculate metalExtract for this extractor (eg. when a neighbour dies)
void Sim::ReCalculateMetalExtraction(Unit& u) {
	UnitEconomy& e = u.eco;
	e.metalExtract = 0;

	for (MetalSquareOfControl& msqr : e.metalAreaOfControl) {
		metalMap_.RemoveExtraction(msqr.x, msqr.z, msqr.extractionDepth);

		if (u.activated) {
			// extraction is done in a cylinder
			msqr.extractionDepth = metalMap_.RequestExtraction(msqr.x, msqr.z, e.extractionDepth);
			e.metalExtract += (msqr.extractionDepth * metalMap_.GetMetalAmount(msqr.x, msqr.z));
		}
	}
	ExtractionRateChanged(u);
}

}  // namespace barsim
