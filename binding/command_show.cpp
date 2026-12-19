// Shows one model from four sides, so that whoever made it can look at it.
#include "command_garage.h"
#include "command_model.h"

#include <godot_cpp/classes/gd_script.hpp>
#include <godot_cpp/classes/animation_player.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/expression.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/skeleton3d.hpp>
#include <godot_cpp/classes/sub_viewport.hpp>
#include <godot_cpp/classes/texture_rect.hpp>
#include <godot_cpp/classes/viewport_texture.hpp>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/classes/world3d.hpp>
#include <godot_cpp/classes/world_environment.hpp>

#include <set>

using namespace godot;

struct Found {
	AABB box;
	bool any = false;
	int64_t triangles = 0, meshes = 0, bones = 0;
	std::set<Ref<Material>> materials;
	Array animations;
};

static void look_over(Node *node, const Transform3D &above, Found &found) {
	Node3D *node3d = Object::cast_to<Node3D>(node);
	const Transform3D here = node3d ? above * node3d->get_transform() : above;
	if (MeshInstance3D *part = Object::cast_to<MeshInstance3D>(node)) {
		const Ref<Mesh> mesh = part->get_mesh();
		if (mesh.is_valid()) {
			const AABB box = here.xform(mesh->get_aabb());
			found.box = found.any ? found.box.merge(box) : box;
			found.any = true;
			found.meshes++;
			found.triangles += mesh->get_faces().size() / 3;
			for (int i = 0; i < mesh->get_surface_count(); i++) {
				const Ref<Material> material = mesh->surface_get_material(i);
				if (material.is_valid()) {
					found.materials.insert(material);
				}
			}
		}
	} else if (Skeleton3D *skeleton = Object::cast_to<Skeleton3D>(node)) {
		found.bones += skeleton->get_bone_count();
	} else if (AnimationPlayer *player = Object::cast_to<AnimationPlayer>(node)) {
		for (const String &name : player->get_animation_list()) {
			found.animations.push_back(name);
		}
	}
	for (int i = 0; i < node->get_child_count(); i++) {
		look_over(node->get_child(i), here, found);
	}
}

// `what`: the model's file; on more lines, what a CommandGarage is to do to it first, which is saved if all of it could be done.
Dictionary command_show(SceneTree *tree, const String &what) {
	Dictionary about;
	String path = what.get_slice("\n", 0);
	Ref<CommandGarage> garage;
	if (path != what) {
		garage.instantiate();
		if (garage->open(path)->model() == nullptr) {
			about["error"] = path + String(" is not a model that can be changed");
			return about;
		}
		Array said;
		for (const String &line : what.substr(path.length() + 1).split("\n", false)) {
			Ref<Expression> expression;
			expression.instantiate();
			Variant got;
			if (expression->parse(line) == OK) {
				got = expression->execute(Array(), *garage, false);
			}
			if (!expression->get_error_text().is_empty()) {
				about["error"] = line + String(": ") + expression->get_error_text() + " (so nothing was saved)";
				return about;
			}
			const Array rows = got;
			for (int i = 0; got.get_type() == Variant::ARRAY && i < rows.size(); i++) {
				said.push_back(String(rows[i]));
			}
			if (got.get_type() != Variant::ARRAY && got.get_type() != Variant::NIL && got.get_type() != Variant::OBJECT) {
				said.push_back(got.stringify());
			}
		}
		if (!said.is_empty()) {
			about["said"] = said;
		}
		if (garage->is_changed() && !garage->save("")) {
			about["error"] = "it could not be saved";
			return about;
		}
	}
	const Ref<Resource> loaded = garage.is_valid() ? Ref<Resource>() : ResourceLoader::get_singleton()->load(path);
	const Ref<PackedScene> scene = loaded;
	const Ref<GDScript> script = loaded;
	Node *model = garage.is_valid() ? garage->model() : nullptr;
	if (model) {
	} else if (scene.is_valid()) {
		model = scene->instantiate();
	} else if (script.is_valid() && script->can_instantiate() && script->get_instance_base_type() == StringName("CommandModel")) {
		const Ref<CommandModel> made = const_cast<GDScript *>(*script)->call("new");
		MeshInstance3D *part = memnew(MeshInstance3D);
		part->set_mesh(made->mesh());
		model = part;
	}
	if (model == nullptr) {
		about["error"] = path + String(" is not a model: give a script that extends CommandModel, or a .glb, .gltf, .fbx or .tscn");
		return about;
	}
	Found found;
	look_over(model, Transform3D(), found);
	if (!found.any) {
		if (garage.is_null()) {
			memdelete(model);
		}
		about["error"] = path + String(" has nothing to see");
		return about;
	}
	Window *window = tree->get_root();
	window->set_content_scale_mode(Window::CONTENT_SCALE_MODE_DISABLED);
	const Vector2i size = window->get_size();

	Ref<Environment> air;
	air.instantiate();
	air->set_background(Environment::BG_COLOR);
	air->set_bg_color(Color(0.32, 0.34, 0.37));
	air->set_ambient_source(Environment::AMBIENT_SOURCE_COLOR);
	air->set_ambient_light_color(Color(1, 1, 1));
	air->set_ambient_light_energy(0.45);
	WorldEnvironment *sky = memnew(WorldEnvironment);
	sky->set_environment(air);
	Node3D *root = memnew(Node3D);
	root->add_child(sky);
	root->add_child(model);
	DirectionalLight3D *sun = memnew(DirectionalLight3D);
	sun->set_rotation_degrees(Vector3(-50, 145, 0));
	root->add_child(sun);
	window->add_child(root);

	const Vector3 middle = found.box.get_center();
	const double radius = MAX(found.box.size.length() * 0.5, 0.001);
	const struct {
		const char *name;
		Vector3 from;
	} sides[] = { { "front (-z)", Vector3(0, 0, -1) }, { "right (+x)", Vector3(1, 0, 0) }, { "top, front down", Vector3(0, 1, 0) }, { "from above", Vector3(1, 0.8, -1.4) } };
	for (int i = 0; i < 4; i++) {
		SubViewport *view = memnew(SubViewport);
		view->set_size(size / 2);
		view->set_msaa_3d(Viewport::MSAA_4X);
		view->set_update_mode(SubViewport::UPDATE_ALWAYS);
		window->add_child(view);
		view->set_world_3d(window->get_world_3d());
		Camera3D *camera = memnew(Camera3D);
		view->add_child(camera);
		camera->set_fov(30);
		const double far = radius / Math::sin(Math::deg_to_rad(15.0)) * 1.02;
		camera->set_near(far * 0.01);
		camera->set_far(far * 4);
		camera->look_at_from_position(middle + sides[i].from.normalized() * far, middle, i == 2 ? Vector3(0, 0, 1) : Vector3(0, 1, 0));
		camera->set_current(true);
		TextureRect *part = memnew(TextureRect);
		part->set_texture(view->get_texture());
		part->set_position(Vector2(i % 2 * size.x / 2, i / 2 * size.y / 2));
		window->add_child(part);
		Label *name = memnew(Label);
		name->set_text(sides[i].name);
		name->set_position(Vector2(8, 4));
		part->add_child(name);
	}
	about["triangles"] = found.triangles;
	about["meshes"] = found.meshes;
	about["materials"] = int64_t(found.materials.size());
	about["bones"] = found.bones;
	about["animations"] = found.animations;
	about["size"] = Array::make(Math::snapped(double(found.box.size.x), 0.001), Math::snapped(double(found.box.size.y), 0.001), Math::snapped(double(found.box.size.z), 0.001));
	about["lowest_y"] = Math::snapped(double(found.box.position.y), 0.001);
	return about;
}
