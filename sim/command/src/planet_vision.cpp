// Command native simulation core (GPL v2 or later).
#include "commandsim/planet_sim.h"

#include <algorithm>
#include <cmath>

namespace commandsim {
namespace {
constexpr int Size = PlanetSim::FogSize;
constexpr int Tile = 6;
constexpr int Cells = 6 * Size * Size;
int Cell(int face, int x, int y) { return (face * Size + y) * Size + x; }

double Distance2(const DVec3& a, const DVec3& b) {
	const double x = a.x-b.x, y = a.y-b.y, z = a.z-b.z;
	return x*x+y*y+z*z;
}

// Godot's cubemap face and texture coordinate conventions, independent of the terrain mesh.
DVec3 Sample(int face, int x, int y) {
	const double u = (x + 0.5) * 2 / Size - 1, v = (y + 0.5) * 2 / Size - 1;
	const DVec3 raw[] = {{1,-v,-u},{-1,-v,u},{u,1,v},{u,-1,-v},{u,-v,1},{-u,-v,-1}};
	const auto& d = raw[face];
	const double length = std::sqrt(d.x*d.x+d.y*d.y+d.z*d.z);
	return {d.x/length,d.y/length,d.z/length};
}

int Nearest(const DVec3& d) {
	const double ax = std::abs(d.x), ay = std::abs(d.y), az = std::abs(d.z);
	int face;
	double u,v;
	if (ax >= ay && ax >= az) { face = d.x > 0 ? 0 : 1; u = (d.x > 0 ? -d.z : d.z)/ax; v = -d.y/ax; }
	else if (ay >= az) { face = d.y > 0 ? 2 : 3; u = d.x/ay; v = (d.y > 0 ? d.z : -d.z)/ay; }
	else { face = d.z > 0 ? 4 : 5; u = (d.z > 0 ? d.x : -d.x)/az; v = -d.y/az; }
	const auto pixel = [](double coordinate) { return std::clamp(int((coordinate+1)*Size/2),0,Size-1); };
	return Cell(face,pixel(u),pixel(v));
}

struct TileBounds { int face,x,y; DVec3 center; double radius; };
struct Grid {
	std::array<DVec3,Cells> samples;
	std::vector<TileBounds> tiles;
	Grid() {
		for (int f=0; f<6; ++f) for (int y=0; y<Size; ++y) for (int x=0; x<Size; ++x)
			samples[Cell(f,x,y)] = Sample(f,x,y);
		for (int f=0; f<6; ++f) for (int y=0; y<Size; y+=Tile) for (int x=0; x<Size; x+=Tile) {
			TileBounds box{f,x,y,samples[Cell(f,x+Tile/2,y+Tile/2)],0};
			for (int j=y; j<y+Tile; ++j) for (int i=x; i<x+Tile; ++i)
				box.radius = std::max(box.radius,std::sqrt(Distance2(box.center,samples[Cell(f,i,j)])));
			tiles.push_back(box);
		}
	}
};
}

void PlanetSim::ApplyTerrainEye(const TerrainEye& eye, bool add, bool remember) {
	static const Grid grid;
	auto& map = fogMaps_[{eye.team,eye.planet}];
	const auto& center = grid.samples[eye.cell];
	for (const auto& tile : grid.tiles) {
		const double bound = tile.radius + eye.reach + 1e-12;
		if (Distance2(tile.center,center) > bound*bound) continue;
		for (int y=tile.y; y<tile.y+Tile; ++y) for (int x=tile.x; x<tile.x+Tile; ++x) {
			const int cell = Cell(tile.face,x,y);
			if (Distance2(center,grid.samples[cell]) > eye.reach*eye.reach) continue;
			if (add) {
				++map.visible[cell];
				if (remember) map.explored[cell/8] |= uint8_t(1 << (cell%8));
			} else --map.visible[cell];
		}
	}
}

void PlanetSim::UpdateTerrainVision(bool remember) {
	if (sensors_.empty()) return;
	for (const auto& [id, unit] : units) {
		if (unit.dead || unit.progress < 1 || unit.carrier >= 0 || unit.transitUntil >= 0) continue;
		const double range = unit.def->IsAirUnit() && unit.def->IsTransportUnit() ? 100 : unit.def->sightDistance;
		if (range <= 0) continue;
		const TerrainEye eye{unit.team,unit.planet,Nearest(unit.dir),range/planets[unit.planet].radius};
		auto it = terrainEyes_.find(id);
		if (it != terrainEyes_.end()) {
			if (eye == it->second) continue;
			ApplyTerrainEye(it->second,false,false);
			it->second = eye;
		} else terrainEyes_.emplace(id,eye);
		ApplyTerrainEye(eye,true,remember);
	}
	for (auto it = terrainEyes_.begin(); it != terrainEyes_.end();) {
		const auto unit = units.find(it->first);
		if (unit != units.end() && !unit->second.dead && unit->second.carrier < 0 && unit->second.transitUntil < 0) { ++it; continue; }
		ApplyTerrainEye(it->second,false,false);
		it = terrainEyes_.erase(it);
	}
}

uint8_t PlanetSim::FogValue(int team, int planet, int face, int x, int y) const {
	if (team < 0) return 255;
	if (face < 0 || face >= 6 || x < 0 || x >= Size || y < 0 || y >= Size) return 0;
	const int cell = Cell(face,x,y);
	const auto value = [&](int observer) -> uint8_t {
		const auto it = fogMaps_.find({observer,planet});
		if (it == fogMaps_.end()) return 0;
		const auto& map = it->second;
		if (map.visible[cell]) return 255;
		return map.explored[cell/8] & (1 << (cell%8)) ? 120 : 0;
	};
	uint8_t known = value(team);
	if (!allies_.empty()) for (int other=0; other<int(teams.size()) && known<255; ++other)
		if (other != team && Allied(team,other)) known = std::max(known,value(other));
	return known;
}
} // namespace commandsim
