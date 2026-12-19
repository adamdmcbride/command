// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// SmoothHeightMesh, function by function from Sim/Misc/SmoothHeightMesh.cpp.
// Recoil's row maximum uses SSE max over groups of four; a maximum does not
// depend on the order it is taken in, so a plain loop gives the same floats.
// The running sums of the two blur passes are kept exactly as written there
// (`avg += (-lv) + rv`): their rounding is part of the result.
#include "barsim/smooth_height_mesh.h"

#include <algorithm>
#include <limits>

#include "barsim/fmath.h"
#include "barsim/map.h"

namespace barsim {

namespace {

float Interpolate(float x, float y, const int maxx, const int maxy, const float res, const float* heightmap) {
	x = std::clamp(x / res, 0.0f, float(maxx));
	y = std::clamp(y / res, 0.0f, float(maxy));
	const int sx = std::clamp(ToInt(x), 0, maxx - 1);
	const int sy = std::clamp(ToInt(y), 0, maxy - 1);
	const float dx = (x - float(sx));
	const float dy = (y - float(sy));

	const int sxp1 = std::min(sx + 1, maxx - 1);
	const int syp1 = std::min(sy + 1, maxy - 1);

	const float h1 = heightmap[sx + sy * maxx];
	const float h2 = heightmap[sxp1 + sy * maxx];
	const float h3 = heightmap[sx + syp1 * maxx];
	const float h4 = heightmap[sxp1 + syp1 * maxx];

	const float hi1 = Mix(h1, h2, dx);
	const float hi2 = Mix(h3, h4, dx);
	return Mix(hi1, hi2, dy);
}

struct Ground {
	const float* heightMap;
	int mapxp1;
	// GetRealGroundHeight
	float operator()(int x, int y, int resolution) const { return heightMap[(x + y * mapxp1) * resolution]; }
};

void FindMaximumColumnHeights(const Ground& ground, const int mapX, const int mapY, const int y, const int minx, const int maxx,
                              const int winSize, const int resolution, std::vector<float>& colsMaxima, std::vector<int>& maximaRows) {
	(void)mapX;
	const int miny = std::max(y - winSize, 0);
	const int maxy = std::min(y + winSize, mapY - 1);

	for (int y1 = miny; y1 <= maxy; ++y1) {
		for (int x = minx; x <= maxx; ++x) {
			const float curh = ground(x, y1, resolution);

			if (curh >= colsMaxima[size_t(x)]) {
				colsMaxima[size_t(x)] = curh;
				maximaRows[size_t(x)] = y1;
			}
		}
	}
}

void FindRadialMaximum(const int mapX, int y, int minx, int maxx, int winSize, const std::vector<float>& colsMaxima,
                       std::vector<float>& mesh) {
	for (int x = minx; x <= maxx; ++x) {
		float maxRowHeight = -std::numeric_limits<float>::max();

		// the maximum of the column maxima within winSize along the row. Recoil
		// loads four at a time from startx, startx + 4, ... and last from
		// endx - 3: together exactly colsMaxima[startx .. endx], provided the
		// window is at least four wide (Init makes the radius at least 4).
		const int startx = std::max(x - winSize, 0);
		const int endx = std::min(x + winSize, mapX - 1);
		for (int i = std::min(startx, std::max(endx - 3, 0)); i <= endx; ++i) maxRowHeight = std::max(maxRowHeight, colsMaxima[size_t(i)]);

		mesh[size_t(x + y * mapX)] = maxRowHeight;
	}
}

void AdvanceMaximas(const Ground& ground, const int mapY, const int y, const int minx, const int maxx, const int winSize,
                    const int resolution, std::vector<float>& colsMaxima, std::vector<int>& maximaRows) {
	// fix remaining maximums after a pass
	const int miny = std::max(y - winSize, 0);
	const int virtualRow = y + winSize;
	const int maxy = std::min(virtualRow, mapY - 1);

	for (int x = minx; x <= maxx; ++x) {
		if (maximaRows[size_t(x)] < miny) {
			// find a new maximum if the old one left the window
			colsMaxima[size_t(x)] = -std::numeric_limits<float>::max();

			for (int y1 = miny; y1 <= maxy; ++y1) {
				const float h = ground(x, y1, resolution);

				if (h >= colsMaxima[size_t(x)]) {
					colsMaxima[size_t(x)] = h;
					maximaRows[size_t(x)] = y1;
				}
			}
		} else if (virtualRow < mapY) {
			// else, just check if a new maximum has entered the window
			const float h = ground(x, maxy, resolution);

			if (h >= colsMaxima[size_t(x)]) {
				colsMaxima[size_t(x)] = h;
				maximaRows[size_t(x)] = maxy;
			}
		}
	}
}

void BlurHorizontal(const Ground& ground, const int mapX, const int minX, const int minY, const int maxX, const int maxY,
                    const int blurSize, const int resolution, const std::vector<float>& mesh, std::vector<float>& smoothed) {
	const int lineSize = mapX;
	const int mapMaxX = mapX - 1;

	for (int y = minY; y <= maxY; ++y) {
		float avg = 0.0f;
		float lv = 0;
		float rv = 0;
		float weight = 1.f / (float(blurSize * 2 + 1));
		int li = minX - blurSize;
		int ri = minX + blurSize;

		for (int x1 = li; x1 <= ri; ++x1) {
			avg += mesh[size_t(std::max(0, std::min(x1, mapMaxX)) + y * lineSize)];
		}
		// ri should point to the next value to add to the averages
		ri++;

		for (int x = minX; x <= maxX; ++x) {
			// Remove the oldest height value (lv) and add the newest height value (rv)
			avg += (-lv) + rv;
			const float gh = ground(x, y, resolution);
			smoothed[size_t(x + y * lineSize)] = std::max(gh, avg * weight);

			// Get the values to add/remove for next iteration
			lv = mesh[size_t(std::max(0, std::min(li, mapMaxX)) + y * lineSize)];
			rv = mesh[size_t(std::min(ri, mapMaxX) + y * lineSize)];
			li++; ri++;
		}
	}
}

void BlurVertical(const Ground& ground, const int mapX, const int mapY, const int minX, const int minY, const int maxX, const int maxY,
                  const int blurSize, const int resolution, const std::vector<float>& mesh, std::vector<float>& smoothed) {
	const int lineSize = mapX;
	const int mapMaxY = mapY - 1;

	for (int x = minX; x <= maxX; ++x) {
		float avg = 0.0f;
		float lv = 0;
		float rv = 0;
		float weight = 1.f / (float(blurSize * 2 + 1));
		int li = minY - blurSize;
		int ri = minY + blurSize;
		for (int y1 = li; y1 <= ri; ++y1) {
			avg += mesh[size_t(x + std::max(0, std::min(y1, mapMaxY)) * lineSize)];
		}
		ri++;

		for (int y = minY; y <= maxY; ++y) {
			avg += (-lv) + rv;
			const float gh = ground(x, y, resolution);
			smoothed[size_t(x + y * lineSize)] = std::max(gh, avg * weight);

			lv = mesh[size_t(x + std::max(0, std::min(li, mapMaxY)) * lineSize)];
			rv = mesh[size_t(x + std::min(ri, mapMaxY) * lineSize)];
			li++; ri++;
		}
	}
}

void CopyMeshPart(int mapx, int minX, int minY, int maxX, int maxY, const std::vector<float>& src, std::vector<float>& dest) {
	for (int y = minY; y <= maxY; ++y) {
		const int startIdx = minX + y * mapx;
		const int endIdx = maxX + y * mapx + 1;
		std::copy(src.begin() + startIdx, src.begin() + endIdx, dest.begin() + startIdx);
	}
}

}  // namespace

void SmoothHeightMesh::Init(const Map* map, int res, int smoothRad, bool enable) {
	Kill();
	map_ = map;
	enabled = enable;

	// we use SSE in performance sensitive code, don't let the window size be too small.
	if (smoothRad < 4) smoothRad = 4;

	fmaxx = float(map->mapx * SQUARE_SIZE);
	fmaxy = float(map->mapy * SQUARE_SIZE);
	fresolution = float(res * SQUARE_SIZE);

	resolution = res;
	maxx = map->mapx / resolution;
	maxy = map->mapy / resolution;

	smoothRadius = std::max(1, smoothRad);

	InitMapChangeTracking();
	InitDataStructures();

	if (enabled) MakeSmoothMesh();
}

void SmoothHeightMesh::InitMapChangeTracking() {
	const int damageTrackWidth = maxx / SAMPLES_PER_QUAD + (maxx % SAMPLES_PER_QUAD ? 1 : 0);
	const int damageTrackHeight = maxy / SAMPLES_PER_QUAD + (maxy % SAMPLES_PER_QUAD ? 1 : 0);
	const int damageTrackQuads = damageTrackWidth * damageTrackHeight;
	mapChangeTrack.damageMap.clear();
	mapChangeTrack.damageMap.resize(size_t(damageTrackQuads));
	mapChangeTrack.width = damageTrackWidth;
	mapChangeTrack.height = damageTrackHeight;
}

void SmoothHeightMesh::InitDataStructures() {
	maximaMesh.assign(size_t(maxx * maxy), 0.0f);
	mesh.assign(size_t(maxx * maxy), 0.0f);
	tempMesh.assign(size_t(maxx * maxy), 0.0f);
	origMesh.assign(size_t(maxx * maxy), 0.0f);
	colsMaxima.clear();
	colsMaxima.resize(size_t(maxx), -std::numeric_limits<float>::max());
	maximaRows.clear();
	maximaRows.resize(size_t(maxx), -1);
}

void SmoothHeightMesh::Kill() {
	mapChangeTrack.damageQueue[0].clear();
	mapChangeTrack.damageQueue[1].clear();
	mapChangeTrack.horizontalBlurQueue.clear();
	mapChangeTrack.verticalBlurQueue.clear();
	// (Recoil keeps queueReleaseOnFrame and activeBuffer across Kill; a new
	// Sim starts from their initial values)
	mapChangeTrack.queueReleaseOnFrame = 0;
	mapChangeTrack.activeBuffer = false;

	mapChangeTrack.damageMap.clear();
	maximaMesh.clear();
	mesh.clear();
	tempMesh.clear();
	origMesh.clear();
}

float SmoothHeightMesh::GetHeight(float x, float y) const {
	return Interpolate(x, y, maxx, maxy, fresolution, mesh.data());
}

float SmoothHeightMesh::GetHeightAboveWater(float x, float y) const {
	return std::max(0.0f, Interpolate(x, y, maxx, maxy, fresolution, mesh.data()));
}

void SmoothHeightMesh::MapChanged(int x1, int y1, int x2, int y2, int frameNum) {
	if (!enabled) return;

	const bool queueWasEmpty = mapChangeTrack.damageQueue[mapChangeTrack.activeBuffer].empty();
	const int res = resolution * SAMPLES_PER_QUAD;
	const int w = mapChangeTrack.width;
	const int h = mapChangeTrack.height;

	const int minX = std::max((x1 - smoothRadius) / res, 0);
	const int minY = std::max((y1 - smoothRadius) / res, 0);
	const int maxX = std::min((x2 + smoothRadius - 1) / res, (w - 1));
	const int maxY = std::min((y2 + smoothRadius - 1) / res, (h - 1));

	for (int y = minY; y <= maxY; ++y) {
		int i = minX + y * w;
		for (int x = minX; x <= maxX; ++x, ++i) {
			if (!mapChangeTrack.damageMap[size_t(i)]) {
				mapChangeTrack.damageMap[size_t(i)] = true;
				mapChangeTrack.damageQueue[mapChangeTrack.activeBuffer].push_back(i);
			}
		}
	}

	const bool queueWasUpdated = !mapChangeTrack.damageQueue[mapChangeTrack.activeBuffer].empty();

	if (queueWasEmpty && queueWasUpdated)
		mapChangeTrack.queueReleaseOnFrame = frameNum + SMOOTH_MESH_UPDATE_DELAY;
}

bool SmoothHeightMesh::UpdateSmoothMeshRequired(int frameNum) {
	const bool flushBuffer = !mapChangeTrack.activeBuffer;
	const bool activeBuffer = mapChangeTrack.activeBuffer;
	const bool currentWorkloadComplete = mapChangeTrack.damageQueue[flushBuffer].empty()
	                                  && mapChangeTrack.horizontalBlurQueue.empty()
	                                  && mapChangeTrack.verticalBlurQueue.empty();

	if (currentWorkloadComplete) {
		const bool activeBufferReady = !mapChangeTrack.damageQueue[activeBuffer].empty()
		                            && frameNum >= mapChangeTrack.queueReleaseOnFrame;
		if (activeBufferReady) mapChangeTrack.activeBuffer = !mapChangeTrack.activeBuffer;
	}

	return !currentWorkloadComplete;
}

void SmoothHeightMesh::UpdateSmoothMeshMaximas(int dminx, int dminy, int dmaxx, int dmaxy) {
	const int winSize = smoothRadius / resolution;
	const Ground ground{map_->corner.data(), map_->mapx + 1};

	const int minX = std::clamp(dminx - winSize, 0, maxx - 1);
	const int maxX = std::clamp(dmaxx + winSize, 0, maxx - 1);

	for (int i = minX; i <= maxX; ++i) colsMaxima[size_t(i)] = -std::numeric_limits<float>::max();
	for (int i = minX; i <= maxX; ++i) maximaRows[size_t(i)] = -1;

	FindMaximumColumnHeights(ground, maxx, maxy, dminy, minX, maxX, winSize, resolution, colsMaxima, maximaRows);

	for (int y = dminy; y <= dmaxy; ++y) {
		FindRadialMaximum(maxx, y, dminx, dmaxx, winSize, colsMaxima, maximaMesh);
		AdvanceMaximas(ground, maxy, y + 1, minX, maxX, winSize, resolution, colsMaxima, maximaRows);
	}
}

void SmoothHeightMesh::UpdateSmoothMesh(int frameNum) {
	if (!enabled) return;

	if (!UpdateSmoothMeshRequired(frameNum)) return;

	const bool flushBuffer = !mapChangeTrack.activeBuffer;
	const bool updateMaxima = !mapChangeTrack.damageQueue[flushBuffer].empty();
	const bool doHorizontalBlur = !mapChangeTrack.horizontalBlurQueue.empty();

	std::deque<int>* activeQueue = nullptr;
	if (updateMaxima)
		activeQueue = &mapChangeTrack.damageQueue[flushBuffer];
	else if (doHorizontalBlur)
		activeQueue = &mapChangeTrack.horizontalBlurQueue;
	else
		activeQueue = &mapChangeTrack.verticalBlurQueue;

	const int damagedAreaIndex = activeQueue->front();
	activeQueue->pop_front();

	// area of the map which to recalculate the height values
	const int damageX = damagedAreaIndex % mapChangeTrack.width;
	const int damageY = damagedAreaIndex / mapChangeTrack.width;
	int dminx = damageX * SAMPLES_PER_QUAD, dminy = damageY * SAMPLES_PER_QUAD;
	int dmaxx = dminx + SAMPLES_PER_QUAD - 1, dmaxy = dminy + SAMPLES_PER_QUAD - 1;

	dminx = std::clamp(dminx, 0, maxx - 1);
	dminy = std::clamp(dminy, 0, maxy - 1);
	dmaxx = std::clamp(dmaxx, 0, maxx - 1);
	dmaxy = std::clamp(dmaxy, 0, maxy - 1);

	if (updateMaxima) {
		UpdateSmoothMeshMaximas(dminx, dminy, dmaxx, dmaxy);

		mapChangeTrack.horizontalBlurQueue.push_back(damagedAreaIndex);
		mapChangeTrack.damageMap[size_t(damagedAreaIndex)] = false;
	} else {
		const int winSize = smoothRadius / resolution;
		const int blurSize = std::max(1, winSize / 2);
		const Ground ground{map_->corner.data(), map_->mapx + 1};

		if (doHorizontalBlur) {
			BlurHorizontal(ground, maxx, dminx, dminy, dmaxx, dmaxy, blurSize, resolution, maximaMesh, tempMesh);
			mapChangeTrack.verticalBlurQueue.push_back(damagedAreaIndex);
		} else {
			BlurVertical(ground, maxx, maxy, dminx, dminy, dmaxx, dmaxy, blurSize, resolution, tempMesh, mesh);
			CopyMeshPart(maxx, dminx, dminy, dmaxx, dmaxy, mesh, tempMesh);
			digestStale_[0] = digestStale_[1] = true;
		}
	}
}

void SmoothHeightMesh::MakeSmoothMesh() {
	// A sliding window is used to reduce computational complexity
	const int winSize = smoothRadius / resolution;

	// blur size is half the window size to create a wider plateau
	const int blurSize = std::max(1, winSize / 2);
	const Ground ground{map_->corner.data(), map_->mapx + 1};

	FindMaximumColumnHeights(ground, maxx, maxy, 0, 0, maxx - 1, winSize, resolution, colsMaxima, maximaRows);

	for (int y = 0; y <= maxy - 1; ++y) {
		FindRadialMaximum(maxx, y, 0, maxx - 1, winSize, colsMaxima, maximaMesh);
		AdvanceMaximas(ground, maxy, y + 1, 0, maxx - 1, winSize, resolution, colsMaxima, maximaRows);
	}

	BlurHorizontal(ground, maxx, 0, 0, maxx - 1, maxy - 1, blurSize, resolution, maximaMesh, tempMesh);
	BlurVertical(ground, maxx, maxy, 0, 0, maxx - 1, maxy - 1, blurSize, resolution, tempMesh, mesh);

	// <mesh> now contains the final smoothed heightmap, save it in origMesh
	std::copy(mesh.begin(), mesh.end(), origMesh.begin());

	// tempMesh should be kept inline with mesh to avoid bluring artefacts in dynamic updates
	std::copy(mesh.begin(), mesh.end(), tempMesh.begin());
	digestStale_[0] = digestStale_[1] = true;
}

bool SmoothHeightMesh::Busy() const {
	return !mapChangeTrack.damageQueue[0].empty() || !mapChangeTrack.damageQueue[1].empty()
	    || !mapChangeTrack.horizontalBlurQueue.empty() || !mapChangeTrack.verticalBlurQueue.empty();
}

void SmoothHeightMesh::Hash(StateSink& sink) const {
	sink.Put(maxx, maxy, resolution, smoothRadius, int(enabled));
	// (a digest of the mesh, renewed when it has changed since the last hash: the
	// mesh is a megabyte, and a match that takes no hash needs none)
	const int which = sink.Old() ? 0 : 1;
	if (digestStale_[which] || sink.Fresh()) {
		uint64_t digest = 1469598103934665603ull;
		if (sink.Old()) {
			for (const float v : mesh) { digest ^= HashBits(v); digest *= 1099511628211ull; }
		} else {
			StateSink part(STATE_HASH_VERSION);
			part.Floats(mesh.data(), mesh.size());
			digest = part.Finish();
		}
		if (!digestStale_[which] && digest != meshDigest_[which]) sink.Fault();
		meshDigest_[which] = digest;
		digestStale_[which] = false;
	}
	sink.U64(meshDigest_[which]);
	// the work in progress only while there is some: the maxima and the
	// half-blurred copy are then part of what the mesh will become
	sink.Put(int(mapChangeTrack.activeBuffer), mapChangeTrack.queueReleaseOnFrame);
	for (const std::deque<int>* q : {&mapChangeTrack.damageQueue[0], &mapChangeTrack.damageQueue[1],
	                                 &mapChangeTrack.horizontalBlurQueue, &mapChangeTrack.verticalBlurQueue}) {
		sink.Put(int(q->size()));
		for (const int v : *q) sink.Put(v);
	}
	if (Busy()) {
		for (const std::vector<float>* m : {&maximaMesh, &tempMesh}) sink.Floats(m->data(), m->size());
	}
}

}  // namespace barsim
