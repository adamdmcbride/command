// The land, from a grid of heights: patches of one small mesh, finer near the camera, drawn in one go; up to five kinds of
// ground on it, grass, and water with waves.
#pragma once
#include "common.h"
#include "grass_tiles.h"
#include "picture.h"
#include "../../../binding/ground_work.h"

#include <memory>

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/ref_counted.hpp>

namespace command {
class CommandGround : public Node3D {
	GDCLASS(CommandGround, Node3D)
public:
	Vector2 get_middle() const { return middle; }
	void use_map_tiles();
	void refresh();
	// All of a CommandLand at once: heights, kinds, materials, grass, and the sea if it is an island. Its middle is at (0, 0).
	void set_land(const Ref<RefCounted> &land);
	// heights: wide * high metres, row by row along x; metres: between neighbours. The land's corner is at this node.
	void set_heights(const PackedFloat32Array &heights, int wide, int high, double metres);
	// The same from a picture's red (any size, for instance 16-bit or float), black at low, white at high.
	void set_height_image(const Ref<Image> &image, double metres, double low, double high);
	double height_at(const Vector2 &at) const;
	Vector3 normal_at(const Vector2 &at) const;
	Vector2 get_size() const { return Vector2((wide - 1) * cell, (high - 1) * cell); }

	// Ground kind 0 to 4, each over those before it. Where: slope in degrees and height in metres it lies between.
	void set_layer(int layer, const Color &colour, const Color &second, double roughness);
	void set_layer_where(int layer, const Vector2 &slope, const Vector2 &height, double soft);
	void set_layer_textures(int layer, const Ref<Texture2D> &colour, const Ref<Texture2D> &normal, double metres);
	void set_layer_images(int layer, const Ref<Image> &colour, const Ref<Image> &normal, double metres);
	void set_mask(const Ref<Texture2D> &mask); // red, green, blue, alpha: how much of kinds 0 to 3 over the whole land
	void set_flat(const Color &colour); // the land in one flat colour, unlit; alpha 0: as it is
	void set_glow(const Ref<Texture2D> &where, double strength); // its red: how much the land shines there (lava)
	// Grass on kind 0 near the camera, this high in metres; 0: none. Pushed aside for `radius` round each of up to 8 places.
	void set_grass(double height);
	void part_grass(const PackedVector3Array &places, double radius);
	void set_normal_map(const Ref<Texture2D> &map, double depth); // over the whole land
	void set_detail(double patches); // how far the fine patches reach; 1 is normal
	void set_live_shadows(bool on);
	// Works the sun's shadow and the sky's shade out once, for lands that keep one sun. Takes the sun's way of shining.
	void bake_shadow(const Vector3 &sun, double soft);
	void clear_shadow();
	// One picture over the whole land, as large as you like: only the tiles near enough to matter are kept on the graphics card. The
	// kinds of ground show through it up close as grain, by `detail` (0 not at all, 1 fully).
	bool set_picture(const Ref<Image> &picture, double detail); // kept in memory
	bool set_picture_folder(const String &folder, double detail); // loaded bit by bit, from where cut_picture put it
	static bool cut_picture(const Ref<Image> &picture, const String &folder, double quality) { return Picture::cut(picture, folder, quality); }
	void set_picture_detail(double detail);
	void set_picture_rock(double how_much); // 0 to 1: breaks up the painting's steep sides, which it only runs down
	void set_picture_pages(int tiles); // most tiles kept on the card, 1.4 MB each; 64 unless set
	void clear_picture();
	int get_picture_waiting() const { return painting ? painting->waiting() : 0; } // tiles still to come
	// Still water at a height over the land, going on `beyond` metres past its edges. clear_to: how far down one can see; shore: how
	// many metres out from the edge the foam reaches. Off again with clear_water.
	void set_water(double level, double clear_to, double shore, double beyond);
	void set_water_colours(const Color &shallow, const Color &deep, const Color &foam);
	void clear_water();
	// How high its highest waves go; 0: none. Unless set, by how wide the water is.
	void set_waves(double height);
	double wave_at(const Vector2 &at) const; // how high the water's top is there now, for what floats
	double depth_at(const Vector2 &at) const; // of the water there when still; 0 on dry land
	Ref<ShaderMaterial> get_water_material() const { return water_look; }
	Ref<Texture2D> get_height_texture() const { return height_map; }
	Ref<ShaderMaterial> get_material() const { return look; }
	Dictionary get_cost() const;
	PackedFloat32Array get_patches() const; // x, z, size of each drawn
	void choose_for(const Vector3 &eye); // picks the patches for a point with no camera (tests)

	CommandGround();
	~CommandGround();
	void _notification(int what);
	static void forget();

	// For water (flow.cpp). The first ground in the scene with a sea, and that sea as cp_sea takes it.
	static CommandGround *with_sea();
	bool tell_sea(float *out5) const;
	static void set_sea_time(double seconds, Object *by); // a physics' waves, which the drawn ones then are
	static Ref<ShaderMaterial> flow_look();
	static void see_from_under(bool under, const std::vector<Ref<ShaderMaterial>> &flows); // whether the eye is under water
	static void wet_ground(const Ref<Texture2D> &map, const Vector4 &fit, const Vector2 &size); // where there is water, for the ground there
	static Ref<ArrayMesh> make_patch(int squares);
	static bool weak(); // a machine with a lesser renderer
	static void set_graph_detail(uint64_t view, adaptive::GroundDetail detail, bool reconcile = false);
	static adaptive::GroundWork work(Viewport *view);

protected:
	static void _bind_methods();

private:
	ObjectID map_tiles;
	bool open_tiles = false, showing_tiles = false;
	Transform3D tile_frame;
	static std::vector<CommandGround *> all;
	static constexpr int N = 32; // squares along a patch
	static constexpr int KINDS = 5;
	struct Span {
		float low, high;
	};
	struct Pick {
		float x, z, size;
		int level;
	};
	int wide = 0, high = 0, levels = 0, root = 0;
	float cell = 1.0f, reach = 1.0f, low_all = 0.0f, high_all = 0.0f;
	std::vector<float> h;
	std::vector<std::vector<Span>> spans; // a level each: lowest and highest of each square of patches
	std::vector<int> across;
	std::vector<Batch> draws; // a few neighbouring patches each, so that the camera and each of the sun's shadow maps draw only what they see
	bool casts = true;
	Ref<ShaderMaterial> look;
	Ref<Texture2D> height_map, normal_map;
	std::vector<Pick> picks;
	Eye last;
	bool dirty = true;
	adaptive::GroundWork drawn;
	void draw_cover(const Eye &eye, adaptive::GroundDetail detail);
	double cost_us = 0.0;
	// what the ground and the grass both know
	struct Layer {
		Color colour, second;
		Vector4 where = Vector4(0, 90, -1e6, 1e6);
		Vector4 feel = Vector4(0.9, 5, 0, 0);
		Ref<Texture2D> map, bumps;
		Ref<Image> images[2];
		float turns = 1; // how far patches of its texture turn, so that it does not repeat
	} layers[KINDS];
	bool layers_new = true, textures_new = false;
	Vector2 middle; // of a CommandLand's land: what it calls (0, 0)
	void tell_picture();
	void both(const StringName &name, const Variant &value);
	void restore_mapped_materials();
	void send_layers();
	bool send_textures();

	static constexpr int THINS = grass_tiles::count;
	Batch blades[THINS]; // all of them, some, few
	Ref<ShaderMaterial> grass_look;
	uint32_t fog_gen = 0; // the fog's number when it was last told to the materials, and which there were
	int fog_have = 0;
	float grass_high = 0.0f;
	void grow(const Eye &e);

	Batch water;
	bool wet = false;
	Ref<ShaderMaterial> water_look;
	Rect2 sheet; // the water's
	float waves = -1.0f, rolling = 0.0f; // how high: asked for (-1: not), and are
	uint64_t waves_from = 0; // physics frame
	double wave_clock() const;
	void ready_waves();
	bool under_land(const Vector2 &at, float size) const;
	void choose_water(const Vector2 &at, float size, float finest, const Eye &eye);
	double still_depth(const Vector2 &at) const;
	float water_level = 0.0f;
	std::unique_ptr<Picture> painting;
	int picture_pages = 64;

	void ready_water();

	void rebuild();
	void draw_picks(Batch &batch, size_t from, size_t to, const AABB &around, int squares = N);
	void choose(int level, int x, int z, const Vector3 &eye);
	float sample(float x, float z) const;
};
} // namespace command
