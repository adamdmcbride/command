// One great picture laid over the whole land, too large to keep at once: cut into tiles at every size, of which only those the camera
// is near enough to need are kept on the graphics card. A small table says which tile each square of the land shows.
#pragma once
#include "common.h"

#include <godot_cpp/classes/texture2d_array.hpp>

#include <map>

namespace command {
class Picture {
public:
	static constexpr int PAGE = 512, RIM = 4, INNER = PAGE - 2 * RIM; // a tile, with a rim of its neighbours so that no seam shows
	~Picture();
	bool open(const Ref<Image> &image);
	bool open(const String &folder);
	static bool cut(const Ref<Image> &image, const String &folder, double quality);
	void set_pages(int n); // how many tiles are kept at most
	// Chooses what the eye needs, and goes on loading it. True if what the shader should be told has changed.
	bool step(const Eye &eye, const Vector2 &land, float low, float high);
	void tell(ShaderMaterial *m) const;
	int waiting() const { return int(jobs.size()) + missing; }
	int kept() const { return int(held.size()); }

private:
	struct Key {
		int level, x, z;
		bool operator<(const Key &b) const { return level != b.level ? level < b.level : x != b.x ? x < b.x : z < b.z; }
		bool operator!=(const Key &b) const { return level != b.level || x != b.x || z != b.z; }
	};
	struct Want {
		Key key;
		float away;
	};
	struct Job {
		Key key;
		int64_t task = -1;
		Picture *of = nullptr;
		Ref<Image> got;
	};
	int wide = 0, high = 0, top = 0, pages = 64, missing = 0;
	std::vector<Ref<Image>> sizes; // in memory: the picture, half of it, and so on
	String folder; // or on disk
	std::map<Key, int> held; // where each tile is; -1: it could not be loaded
	std::vector<int> spare;
	std::vector<Job *> jobs;
	std::vector<Want> wants;
	Ref<Texture2DArray> array;
	Ref<ImageTexture> table;
	Eye last;
	bool first = true;

	bool ready();
	bool exists(const Key &k) const { return int64_t(k.x) * INNER << k.level < wide && int64_t(k.z) * INNER << k.level < high; }
	Ref<Image> load(const Key &k) const;
	bool put(const Key &k, const Ref<Image> &image); // onto the graphics card, over one no longer wanted
	void choose(const Key &k, const Eye &eye, const Vector2 &land, float low, float high, float fine);
	void write_table();
	void settle(); // waits for what is being loaded
};
} // namespace command
