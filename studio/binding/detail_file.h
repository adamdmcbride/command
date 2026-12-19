// A CommandDetail's model kept in a file, and read a piece at a time as the camera comes to need it: so a game's models may be larger
// than its memory. A piece is a group of clusters; the coarsest are always at hand, so one not yet read only looks coarser.
#pragma once
#include "../graphics/world/native/simplify.h"

#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/texture2d_array.hpp>

#include <atomic>
#include <memory>
#include <vector>

namespace command {
// What a file says of one surface of a model, besides its pieces.
struct Outline {
	Clusters made; // no corners
	std::vector<float> balls; // round each cluster: middle and radius
	std::vector<float> shade; // corners of what rays meet
	godot::AABB box;
	int64_t triangles = 0;
	bool bumps = false;
	godot::String material;
};
// The pieces of one surface, in memory and not.
class Pages {
public:
	struct Place {
		uint64_t at;
		uint32_t size, whole;
	};

private:
	struct Job {
		godot::String path;
		std::vector<int> groups;
		std::vector<Place> places;
		std::vector<godot::PackedByteArray> points, corners; // of each group
		int rows = 0;
		std::atomic<bool> done{ false };

		static void run(void *job);
	};
	godot::String path;
	std::vector<Place> places;
	std::vector<int> layers, held; // each group's: where it is (-1: not read), and how many draw it
	std::vector<uint64_t> left; // when it was last let go of
	std::vector<int> in; // each layer's group, -1: none
	std::vector<bool> root;
	std::vector<std::pair<float, int>> wants;
	std::unique_ptr<Job> job;
	int64_t task = -1;
	uint64_t frame = 0;

	void put(int group, const godot::PackedByteArray &points, const godot::PackedByteArray &corners);

public:
	godot::Ref<godot::Texture2DArray> points, corners;
	int rows = 0; // the most clusters in a group
	uint64_t news = 0; // goes up when more is read

	Pages(const godot::String &from, int most, const std::vector<Place> &where, const std::vector<bool> &roots);
	~Pages();
	int layer(int group) const { return layers[group]; }
	void want(int group, float how_much) { wants.push_back({ how_much, group }); }
	void hold(int group) { held[group]++; }
	void let_go(int group);
	void step(uint64_t now); // once a frame
	int many_in() const;
};

// One surface to write: `points` of 12 numbers each, as CommandDetail has them.
struct Whole {
	Outline outline;
	std::vector<float> points;
};
bool save_detail(const godot::String &path, std::vector<Whole> &surfaces);
bool load_detail(const godot::String &path, std::vector<Outline> &outlines, std::vector<std::shared_ptr<Pages>> &pages);
} // namespace command
