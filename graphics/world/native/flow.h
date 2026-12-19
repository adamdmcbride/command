// Water as it looks, for a CommandPhysics: what flows over its ground, ripples and splashes, and the view from under water.
#pragma once
#include "common.h"

#include <godot_cpp/classes/mesh_instance3d.hpp>

struct World;

namespace command {
class CommandFlow : public Node3D {
	GDCLASS(CommandFlow, Node3D)

	struct Sheet {
		Ref<Image> image;
		Ref<ImageTexture> map;
		Ref<ShaderMaterial> look;
		Batch tiles;
		bool still = false; // and drawn so
	};
	std::vector<Sheet> sheets;
	ObjectID physics;
	Node *blasts = nullptr;
	MeshInstance3D *veil = nullptr; // before the eye, under water
	Ref<ShaderMaterial> veil_look;

	// Ripples and wakes: a square of water round where the camera looks, every few centimetres of it a spring.
	int across = 0;
	float apart = 0;
	int left = 0, top = 0; // where its corner is, in cells
	int lively = 0; // steps until it is still
	bool changed = false, fresh = true; // stepped, since it was drawn
	std::vector<float> high, rise, white;
	PackedByteArray dots;
	Ref<ImageTexture> ripples;
	Vector3 looks; // at

	void draw(World *world, size_t which);
	void ripple(World *world);
	void splash(const char *what, const Vector3 &at, float size);

protected:
	static void _bind_methods() {}

public:
	void begin(Object *of) { physics = of->get_instance_id(); }
	void stepped(World *world);
	void _process(double) override;
	static void forget();
};

// What a CommandPhysics does about water before and after each of its steps.
class Water {
	ObjectID flow;
	bool sea = false; // it has the ground's

public:
	void before(World *world);
	void after(World *world, Object *physics);
};
} // namespace command
