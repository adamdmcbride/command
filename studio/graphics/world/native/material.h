// One material for any model: team colour, glow, wear and damage, and a being-built reveal.
#pragma once
#include "common.h"

#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/node3d.hpp>

namespace command {
class CommandModelMaterial : public ShaderMaterial {
	GDCLASS(CommandModelMaterial, ShaderMaterial)
public:
	enum MaskFrom { MASK_NONE, MASK_TEXTURE, MASK_VERTEX_ALPHA, MASK_KEY_COLOUR };
	CommandModelMaterial();

	// The same surface as an ordinary material (what a glTF file brings).
	static Ref<CommandModelMaterial> from(const Ref<Material> &material);
	// Puts this kind of material on every surface of a model; paint and the rest then change with set_look.
	static void dress(Node3D *model, int mask_from, const Ref<Texture2D> &mask);
	static void set_look(Node3D *model, const Color &team, double damage, double built, double glow, double flash);

	void set_mask(int from, const Ref<Texture2D> &texture, int channel);
	void set_key_colour(const Color &colour, double reach);
	void set_glow(const Ref<Texture2D> &texture, int channel, const Color &colour, double strength, bool in_team_colour);
	// How brightly the team's colour shows in the dark: 0 not at all, as it comes; 0.15 is plain to see; 1 as if fully lit.
	void set_team_floor(double v);
	void set_two_sided(bool v); // both sides of every face are drawn
	void set_wear(double amount, double metres);
	void set_build(const Color &colour, double metres);

	enum { CROWD = 1, PARTIAL = 2, TWO_SIDED = 4 };
	Ref<ShaderMaterial> version(int which) const; // the same look on another version of the shader
	// A game's own shader posed as a crowd's copies are, where it says how (a line //POSING in it: README, "A game's own look");
	// none if it does not. half: for copies that are fading out.
	static Ref<ShaderMaterial> posed(const Ref<Material> &material, bool half);
	static Ref<Shader> shader(int which);
	static void forget(); // lets go of what is shared, before the engine closes

protected:
	static void _bind_methods();

private:
	bool two_sided = false;
	void put(const StringName &name, const Variant &value);
};
std::string posing(const char *text); // the shader with the part-posing functions in
} // namespace command
VARIANT_ENUM_CAST(command::CommandModelMaterial::MaskFrom);
