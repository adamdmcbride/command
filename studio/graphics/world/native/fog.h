// Fog of war: what each side knows of the map (a grid the game fills in) drawn over everything, with marks for what is heard
// but not seen, and for what was last seen where.
#pragma once
#include "common.h"

#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>

namespace command {
class CommandFog : public Node3D {
	GDCLASS(CommandFog, Node3D)
public:
	enum Sight { UNSEEN, SEEN, VISIBLE, DETECTED };

	void set_grid(int wide, int high, double metres, const Vector2 &corner);
	// A byte a cell, row by row along x: UNSEEN, SEEN (before, not now), VISIBLE, or DETECTED (by radar, say: known about now, but not
	// in sight). Sides put together show the best of them: VISIBLE, then DETECTED, then SEEN.
	void set_sight(int side, const PackedByteArray &cells);
	void set_viewers(const PackedInt32Array &sides); // whose sight is drawn, put together
	int get_sight(const Vector3 &at) const;
	void set_fade(double seconds) { fade = seconds; }
	void set_look(const Color &unseen, const Color &known);
	void set_detected_look(const Color &detected); // over what is only detected: its alpha is how dark
	void set_edge(double ragged);

	// On a weak GPU there is no sheet over the picture (it reads the depth, which splits the tile pass): the ground, the grass and the
	// water work the sight out where they are drawn (fogged.gdshaderinc). The fog they take it from, and a number that changes with what
	// it tells them; tell_lite puts it into one of their materials.
	static CommandFog *lite_fog;
	static uint32_t lite_gen;
	void tell_lite(ShaderMaterial *m) const;

	// Makes a see-through material (smoke, fire, beams) show only where its place is in sight, whatever is behind it. One of the
	// game's own shaders is changed where it is, so whoever else sets its numbers still can; a StandardMaterial3D cannot be, so what
	// comes back is to be used in its stead. Solid materials come back as they are: the fog lies over those already.
	Ref<Material> cover(const Ref<Material> &material);
	int cover_all(Node *root); // every see-through thing under a node; how many
	int add_blip(const Vector3 &at, const Color &colour, double pixels, double doubt);
	int add_ghost(const Ref<Mesh> &mesh, const Transform3D &place, const Color &colour);
	void move_blip(int id, const Vector3 &at);
	void remove(int id);
	int get_marks() const;
	void set_paused(bool v) { paused = v; }
	bool get_paused() const { return paused; }
	double get_microseconds() const { return cost_us; }
	void _notification(int what);
	static void forget();

protected:
	static void _bind_methods();

private:
	struct Mark {
		int id;
		Ref<Mesh> mesh; // none: a blip
		Transform3D place;
		Color colour;
		float pixels = 0.0f, doubt = 0.0f;
	};
	struct Ghosts {
		Ref<Mesh> mesh;
		Batch *batch;
	};
	int wide = 0, high = 0, next_id = 1;
	float cell = 1.0f;
	Vector2 corner;
	HashMap<int, PackedByteArray> sides;
	PackedInt32Array viewers;
	std::vector<uint8_t> known;
	std::vector<float> now; // seen now, seen ever, of each cell, as drawn
	std::vector<Mark> marks;
	std::vector<Ghosts> ghosts;
	Batch blips;
	MeshInstance3D *sheet = nullptr;
	std::vector<Ref<ShaderMaterial>> covered;
	Ref<ShaderMaterial> veil, ghost_look, blip_look;
	Ref<ImageTexture> sight;
	double ragged_by = 0.6;
	Color looks[3] = { Color(0.018, 0.022, 0.032, 1.0), Color(0.04, 0.055, 0.085, 0.8), Color(0.03, 0.05, 0.075, 0.62) }; // unseen, known, detected
	bool looked[3] = { false, false, false };
	double fade = 0.35, clock = 0.0, cost_us = 0.0;
	bool paused = false, settling = false, marks_new = false;

	void tell(ShaderMaterial *m) const; // where the sight is
	void tell_all() const;
	void together();
	void ready_made();
	void send();
	void draw_marks();

public:
	~CommandFog();
};
} // namespace command
VARIANT_ENUM_CAST(command::CommandFog::Sight);
