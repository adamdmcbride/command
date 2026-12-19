// BAR native simulation core. Follows Recoil's rules (GPL v2 or later).
//
// SmoothHeightMesh (Sim/Misc/SmoothHeightMesh.*): the smoothed height field
// aircraft fly over. A sliding-window maximum of the corner heights, blurred
// horizontally and then vertically, never below the ground itself. Built once
// at load; after a terrain change the 32x32-sample quads the change touches
// are redone, one phase of one quad per frame, starting a second later.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <vector>

#include "barsim/state_hash.h"

namespace barsim {

class Map;

class SmoothHeightMesh {
public:
	static constexpr int SMOOTH_MESH_UPDATE_DELAY = 30;   // GAME_SPEED
	static constexpr int SAMPLES_PER_QUAD = 32;

	struct MapChangeTrack {
		std::vector<bool> damageMap;
		std::deque<int> damageQueue[2];
		std::deque<int> horizontalBlurQueue;
		std::deque<int> verticalBlurQueue;
		int width = 0;
		int height = 0;
		int queueReleaseOnFrame = 0;
		bool activeBuffer = false;
	};

	// `map` must outlive the mesh (the Sim's own). `res` is
	// modInfo.smoothMeshResDivider, `smoothRad` modInfo.smoothMeshSmoothRadius
	// (both in heightmap squares), `enable` modInfo.enableSmoothMesh.
	void Init(const Map* map, int res, int smoothRad, bool enable);
	void Kill();
	bool Valid() const { return !mesh.empty(); }

	float GetHeight(float x, float y) const;
	float GetHeightAboveWater(float x, float y) const;

	int GetMaxX() const { return maxx; }
	int GetMaxY() const { return maxy; }
	float GetResolution() const { return fresolution; }
	const std::vector<float>& GetMeshData() const { return mesh; }
	const std::vector<float>& GetOriginalMeshData() const { return origMesh; }

	// once per sim frame, between readMap->Update() and mapDamage->Update()
	void UpdateSmoothMesh(int frameNum);
	// CBasicMapDamage::RecalcArea: a rectangle of heightmap squares changed
	void MapChanged(int x1, int y1, int x2, int y2, int frameNum);
	void MakeSmoothMesh();
	// SmoothHeightMesh::SetHeight / AddHeight (Spring.SetSmoothMesh and the
	// rest): one sample, `index` = GetMaxX() * z + x (lane L, SIM-LUA)
	float SetHeight(int index, float h) { digestStale_[0] = digestStale_[1] = true; return (mesh[size_t(index)] = h); }
	float AddHeight(int index, float h) { digestStale_[0] = digestStale_[1] = true; return (mesh[size_t(index)] += h); }

	// every float of the mesh and the queued work, for Sim::StateHash()
	void Hash(StateSink& sink) const;
	// true while a terrain change is still being worked in
	bool Busy() const;

private:
	void InitMapChangeTracking();
	void InitDataStructures();
	void UpdateSmoothMeshMaximas(int dminx, int dminy, int dmaxx, int dmaxy);
	bool UpdateSmoothMeshRequired(int frameNum);

	const Map* map_ = nullptr;
	bool enabled = true;

	int maxx = 0;
	int maxy = 0;
	float fmaxx = 0.0f;
	float fmaxy = 0.0f;
	float fresolution = 0.0f;
	int resolution = 0;
	int smoothRadius = 0;

	std::vector<float> maximaMesh;
	std::vector<float> mesh;
	std::vector<float> tempMesh;
	std::vector<float> origMesh;

	std::vector<float> colsMaxima;
	std::vector<int> maximaRows;

	MapChangeTrack mapChangeTrack;
	mutable uint64_t meshDigest_[2] = {};      // of `mesh`, by the hash version, made when a hash asks for it
	mutable bool digestStale_[2] = {};
};

}  // namespace barsim
