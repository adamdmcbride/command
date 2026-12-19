// What things turn into when they are too small to see: flat icons of one size on the screen, in one draw.
#pragma once
#include "common.h"

#include <godot_cpp/classes/texture2d_array.hpp>

namespace command {
class CommandIcons : public Node3D {
	GDCLASS(CommandIcons, Node3D)
public:
	enum Shape { NONE, CIRCLE, SQUARE, DIAMOND, TRIANGLE, PENTAGON, HEXAGON, SHIELD, CHEVRON, CROSS, STAR, BAR, DOT, SHAPES };

	int add_shape(int shape, int mark); // a drawn icon: a shape, and a smaller one on it
	int add_picture(const Ref<Image> &picture, bool tinted); // the game's own
	int add(int icon, const Vector3 &place, const Color &colour, double across); // across: the thing's real size
	void remove(int id);
	void clear();
	void set_place(int id, const Vector3 &place);
	void set_places(const PackedInt32Array &ids, const PackedVector3Array &places);
	void set_colour(int id, const Color &colour);
	void set_icon(int id, int icon);
	void set_chosen(int id, bool chosen);
	void set_size(double pixels);
	// things at least `big` pixels across have no icon; at `small` or less, nothing but the icon
	void set_changeover(double big, double small);
	double get_blend(int id) const; // 0 no icon, 1 all icon, as last drawn
	int get_drawn() const { return batch.count; }
	double get_microseconds() const { return cost_us; }
	void _notification(int what);
	static void forget();

protected:
	static void _bind_methods();

private:
	friend class CommandCrowd; // hands its copies over to these, and follows them
	struct Thing {
		bool used = false, chosen = false, taken = false; // taken: a crowd's copy is this
		int stamp = 0, icon = 0;
		Vector3 at;
		Color colour;
		float across = 1.0f, blend = 0.0f;
	};
	struct Icon {
		bool picture, tinted;
		int layer;
	};
	struct Plain { // a crowd's copy for which the game gave no icon
		Vector3 at;
		Color colour;
		float across, show;
		bool chosen;
	};
	std::vector<std::pair<const Object *, std::vector<Plain>>> plain; // whose
	int plain_layer = -1;
	uint32_t changes = 0;
	static std::vector<CommandIcons *> all; // in the tree
	void stir() {
		dirty = true;
		changes++;
	}
	float blend_of(const Eye &eye, const Vector3 &at, float across) const;
	void set_plain(const Object *whose, std::vector<Plain> &&marks);
	std::vector<Thing> things;
	std::vector<int> spare;
	std::vector<Icon> icons;
	std::vector<Ref<Image>> shapes, pictures;
	Batch batch;
	Ref<ShaderMaterial> look;
	float pixels = 26.0f, big = 34.0f, small = 18.0f;
	bool dirty = true, icons_new = true;
	Eye last;
	double cost_us = 0.0;
	Thing *thing(int id);
};
} // namespace command
VARIANT_ENUM_CAST(command::CommandIcons::Shape);
