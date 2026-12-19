/**************************************************************************/
/*  test_geometry_instance_3d.cpp                                         */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#include "tests/test_macros.h"

TEST_FORCE_LINK(test_geometry_instance_3d)

#ifndef _3D_DISABLED

#include "core/object/worker_thread_pool.h"
#include "core/os/os.h"
#include "scene/3d/mesh_instance_3d.h"
#include "scene/main/scene_tree.h"
#include "scene/main/window.h"
#include "scene/resources/3d/primitive_meshes.h"
#include "scene/resources/material.h"
#include "scene/resources/shader.h"
#include "servers/rendering/rendering_server.h"

namespace TestGeometryInstance3D {

static const char *SHADER_DAMAGE_TINT = R"(shader_type spatial;
instance uniform vec4 tint : source_color = vec4(1.0, 1.0, 1.0, 1.0);
instance uniform float damage = 0.5;
uniform float gloss = 0.25;
void fragment() { ALBEDO = tint.rgb * (1.0 - damage) * gloss; }
)";

static const char *SHADER_HEAT = R"(shader_type spatial;
instance uniform float heat = 2.0;
void fragment() { ALBEDO = vec3(heat); }
)";

static const char *SHADER_PLAIN = R"(shader_type spatial;
uniform float gloss = 0.25;
void fragment() { ALBEDO = vec3(gloss); }
)";

static Ref<ShaderMaterial> make_material(const char *p_code) {
	Ref<Shader> shader;
	shader.instantiate();
	shader->set_code(p_code);
	Ref<ShaderMaterial> material;
	material.instantiate();
	material->set_shader(shader);
	return material;
}

// The instance shader parameter properties, in listed order.
static Vector<PropertyInfo> instance_parameter_properties(const Object *p_object) {
	List<PropertyInfo> list;
	p_object->get_property_list(&list);
	Vector<PropertyInfo> result;
	for (const PropertyInfo &pi : list) {
		if (String(pi.name).begins_with("instance_shader_parameters/")) {
			result.push_back(pi);
		}
	}
	return result;
}

static Vector<String> names_of(const Vector<PropertyInfo> &p_props) {
	Vector<String> names;
	for (const PropertyInfo &pi : p_props) {
		names.push_back(pi.name);
	}
	return names;
}

static bool same_properties(const Vector<PropertyInfo> &p_a, const Vector<PropertyInfo> &p_b) {
	if (p_a.size() != p_b.size()) {
		return false;
	}
	for (int i = 0; i < p_a.size(); i++) {
		const PropertyInfo &a = p_a[i];
		const PropertyInfo &b = p_b[i];
		if (a.name != b.name || a.type != b.type || a.hint != b.hint || a.hint_string != b.hint_string || a.usage != b.usage) {
			return false;
		}
	}
	return true;
}

static Ref<ArrayMesh> make_array_mesh(int p_surfaces) {
	Ref<BoxMesh> box;
	box.instantiate();
	Ref<ArrayMesh> mesh;
	mesh.instantiate();
	for (int i = 0; i < p_surfaces; i++) {
		mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, box->get_mesh_arrays());
	}
	return mesh;
}

// Listing, duplicate() and freeing, run with a PrimitiveMesh (the node asks the RenderingServer)
// and an ArrayMesh (the node works the list out from its own materials).
static void run_property_list_cases(const Ref<Mesh> &box) {
	Window *root = SceneTree::get_singleton()->get_root();

	SUBCASE("A fresh MeshInstance3D lists no instance shader parameters") {
		MeshInstance3D *fresh = memnew(MeshInstance3D);
		CHECK(instance_parameter_properties(fresh).is_empty());
		root->add_child(fresh);
		CHECK(instance_parameter_properties(fresh).is_empty());
		fresh->set_mesh(box);
		CHECK(instance_parameter_properties(fresh).is_empty());
		// A node without instance uniforms still duplicates with no instance parameter properties.
		Node *dup = fresh->duplicate();
		CHECK(instance_parameter_properties(dup).is_empty());
		memdelete(dup);
		memdelete(fresh);
	}

	SUBCASE("A mesh with instance uniforms lists them in sorted order, with values and defaults") {
		MeshInstance3D *mi = memnew(MeshInstance3D);
		mi->set_mesh(box);
		mi->set_material_override(make_material(SHADER_DAMAGE_TINT));
		root->add_child(mi);

		// Listed in the same frame the material was set.
		Vector<PropertyInfo> props = instance_parameter_properties(mi);
		REQUIRE(props.size() == 2);
		CHECK(props[0].name == "instance_shader_parameters/damage");
		CHECK(props[0].type == Variant::FLOAT);
		CHECK(props[1].name == "instance_shader_parameters/tint");
		CHECK(props[1].type == Variant::COLOR);
		// Not set: shown in the editor with a default (checkable) but not stored.
		CHECK(props[0].usage == (PROPERTY_USAGE_EDITOR | PROPERTY_USAGE_CHECKABLE));
		CHECK(double(mi->get("instance_shader_parameters/damage")) == doctest::Approx(0.5));
		CHECK(Color(mi->get("instance_shader_parameters/tint")) == Color(1, 1, 1, 1));

		CHECK(mi->property_get_revert("instance_shader_parameters/damage") == Variant(0.5));

		mi->set_instance_shader_parameter("damage", 0.25);
		props = instance_parameter_properties(mi);
		REQUIRE(props.size() == 2);
		CHECK(props[0].usage == (PROPERTY_USAGE_EDITOR | PROPERTY_USAGE_STORAGE | PROPERTY_USAGE_CHECKABLE | PROPERTY_USAGE_CHECKED));
		CHECK(props[1].usage == (PROPERTY_USAGE_EDITOR | PROPERTY_USAGE_CHECKABLE));
		CHECK(double(mi->get_instance_shader_parameter("damage")) == doctest::Approx(0.25));

		// Listing again without any change gives the same result.
		CHECK(same_properties(props, instance_parameter_properties(mi)));

		memdelete(mi);
	}

	SUBCASE("A value set before the material exists is kept once the material arrives") {
		MeshInstance3D *mi = memnew(MeshInstance3D);
		mi->set_mesh(box);
		root->add_child(mi);
		mi->set_instance_shader_parameter("damage", 0.75);
		mi->set_material_override(make_material(SHADER_DAMAGE_TINT));
		Vector<PropertyInfo> props = instance_parameter_properties(mi);
		REQUIRE(props.size() == 2);
		CHECK(double(mi->get_instance_shader_parameter("damage")) == doctest::Approx(0.75));
		memdelete(mi);
	}

	SUBCASE("A material or shader change is seen in the same frame") {
		MeshInstance3D *mi = memnew(MeshInstance3D);
		mi->set_mesh(box);
		Ref<ShaderMaterial> material = make_material(SHADER_DAMAGE_TINT);
		mi->set_material_override(material);
		root->add_child(mi);
		mi->set_instance_shader_parameter("damage", 0.25);
		CHECK(names_of(instance_parameter_properties(mi)) == Vector<String>{ "instance_shader_parameters/damage", "instance_shader_parameters/tint" });

		// Swap the override material, then list right away.
		mi->set_material_override(make_material(SHADER_HEAT));
		CHECK(names_of(instance_parameter_properties(mi)) == Vector<String>{ "instance_shader_parameters/heat" });
		CHECK(double(mi->get_instance_shader_parameter("heat")) == doctest::Approx(2.0));

		// Swap back, then list right away: the value set earlier on the node is still applied.
		// (Changing the shader code of a material already in use is checked with the real
		// renderer in the M5 benchmark run: the dummy renderer used by these tests does not
		// notify instances of material or shader changes.)
		mi->set_material_override(make_material(SHADER_DAMAGE_TINT));
		CHECK(names_of(instance_parameter_properties(mi)) == Vector<String>{ "instance_shader_parameters/damage", "instance_shader_parameters/tint" });
		CHECK(double(mi->get_instance_shader_parameter("damage")) == doctest::Approx(0.25));

		// A material without instance uniforms removes them from the list.
		mi->set_material_override(make_material(SHADER_PLAIN));
		CHECK(instance_parameter_properties(mi).is_empty());

		// Surface override material and next pass are both followed.
		mi->set_material_override(Ref<Material>());
		Ref<ShaderMaterial> surface_material = make_material(SHADER_PLAIN);
		surface_material->set_next_pass(make_material(SHADER_HEAT));
		mi->set_surface_override_material(0, surface_material);
		CHECK(names_of(instance_parameter_properties(mi)) == Vector<String>{ "instance_shader_parameters/heat" });

		// Material overlay.
		mi->set_material_overlay(make_material(SHADER_DAMAGE_TINT));
		CHECK(names_of(instance_parameter_properties(mi)) == Vector<String>{ "instance_shader_parameters/damage", "instance_shader_parameters/heat", "instance_shader_parameters/tint" });

		memdelete(mi);
	}

	SUBCASE("Listing one node among many dirty instances leaves the others correct") {
		Ref<ShaderMaterial> material = make_material(SHADER_DAMAGE_TINT);
		Vector<MeshInstance3D *> nodes;
		for (int i = 0; i < 64; i++) {
			MeshInstance3D *mi = memnew(MeshInstance3D);
			mi->set_mesh(box);
			mi->set_material_override(i % 2 ? Ref<Material>(material) : Ref<Material>(make_material(SHADER_HEAT)));
			root->add_child(mi);
			mi->set_position(Vector3(i, 0, 0));
			nodes.push_back(mi);
		}
		// Only the first node is listed while the rest stay dirty.
		CHECK(names_of(instance_parameter_properties(nodes[0])) == Vector<String>{ "instance_shader_parameters/heat" });
		for (int i = 0; i < nodes.size(); i++) {
			const Vector<String> expected = i % 2 ? Vector<String>{ "instance_shader_parameters/damage", "instance_shader_parameters/tint" } : Vector<String>{ "instance_shader_parameters/heat" };
			CHECK(names_of(instance_parameter_properties(nodes[i])) == expected);
		}
		for (MeshInstance3D *mi : nodes) {
			memdelete(mi);
		}
	}

	SUBCASE("Freeing fresh and listed meshes among many dirty instances leaves the others correct") {
		Ref<ShaderMaterial> material = make_material(SHADER_DAMAGE_TINT);
		Vector<MeshInstance3D *> nodes;
		for (int i = 0; i < 64; i++) {
			MeshInstance3D *mi = memnew(MeshInstance3D);
			mi->set_mesh(box);
			mi->set_material_override(material);
			root->add_child(mi);
			mi->set_position(Vector3(i, 0, 0));
			nodes.push_back(mi);
		}
		// A fresh node, listed and freed while the others are still dirty.
		MeshInstance3D *fresh = memnew(MeshInstance3D);
		CHECK(instance_parameter_properties(fresh).is_empty());
		memdelete(fresh);
		// A node in the tree, dirty, freed without being listed.
		nodes[0]->set_position(Vector3(0, 1, 0));
		memdelete(nodes[0]);
		nodes.remove_at(0);
		// A visibility parent and its child: freed with the full update.
		nodes[1]->set_visibility_parent(nodes[0]->get_path());
		nodes[0]->set_position(Vector3(0, 2, 0));
		nodes[1]->set_position(Vector3(0, 3, 0));
		memdelete(nodes[1]);
		nodes.remove_at(1);
		for (MeshInstance3D *mi : nodes) {
			mi->set_position(mi->get_position() + Vector3(0, 0, 1));
			CHECK(names_of(instance_parameter_properties(mi)) == Vector<String>{ "instance_shader_parameters/damage", "instance_shader_parameters/tint" });
		}
		for (MeshInstance3D *mi : nodes) {
			memdelete(mi);
		}
	}

	SUBCASE("duplicate() keeps instance uniform values and the property list") {
		MeshInstance3D *mi = memnew(MeshInstance3D);
		mi->set_mesh(box);
		mi->set_material_override(make_material(SHADER_DAMAGE_TINT));
		root->add_child(mi);
		mi->set_instance_shader_parameter("damage", 0.125);
		mi->set_instance_shader_parameter("tint", Color(1, 0, 0, 1));

		MeshInstance3D *dup = Object::cast_to<MeshInstance3D>(mi->duplicate());
		REQUIRE(dup != nullptr);
		CHECK(double(dup->get_instance_shader_parameter("damage")) == doctest::Approx(0.125));
		CHECK(Color(dup->get_instance_shader_parameter("tint")) == Color(1, 0, 0, 1));
		CHECK(same_properties(instance_parameter_properties(mi), instance_parameter_properties(dup)));

		// The copy also works once it is in the tree, and a duplicate of a duplicate keeps the values.
		root->add_child(dup);
		CHECK(double(dup->get_instance_shader_parameter("damage")) == doctest::Approx(0.125));
		MeshInstance3D *dup2 = Object::cast_to<MeshInstance3D>(dup->duplicate());
		REQUIRE(dup2 != nullptr);
		CHECK(double(dup2->get_instance_shader_parameter("damage")) == doctest::Approx(0.125));
		CHECK(Color(dup2->get_instance_shader_parameter("tint")) == Color(1, 0, 0, 1));
		CHECK(same_properties(instance_parameter_properties(mi), instance_parameter_properties(dup2)));

		memdelete(dup2);
		memdelete(dup);
		memdelete(mi);
	}
}

TEST_CASE("[SceneTree][GeometryInstance3D] Instance shader parameter property list, PrimitiveMesh") {
	Ref<BoxMesh> box;
	box.instantiate();
	run_property_list_cases(box);
}

TEST_CASE("[SceneTree][GeometryInstance3D] Instance shader parameter property list, ArrayMesh") {
	run_property_list_cases(make_array_mesh(1));
}

// What the RenderingServer lists for the node, as GeometryInstance3D::_get_property_list() built it before.
struct ServerParameter {
	PropertyInfo info;
	Variant default_value;
};

static Vector<ServerParameter> server_parameters(GeometryInstance3D *p_node) {
	List<PropertyInfo> list;
	RS::get_singleton()->instance_geometry_get_shader_parameter_list(p_node->get_instance(), &list);
	Vector<ServerParameter> result;
	for (const PropertyInfo &pi : list) {
		ServerParameter p;
		p.info = pi;
		p.default_value = RS::get_singleton()->instance_geometry_get_shader_parameter_default_value(p_node->get_instance(), pi.name);
		result.push_back(p);
	}
	return result;
}

// The node's listing, defaults and set values match the RenderingServer's.
static void check_matches_server(GeometryInstance3D *p_node, const Vector<String> &p_set_names, const String &p_step) {
	const CharString step = p_step.utf8();
	INFO(step.get_data());
	const Vector<ServerParameter> server = server_parameters(p_node);
	const Vector<PropertyInfo> props = instance_parameter_properties(p_node);
	REQUIRE(props.size() == server.size());
	for (int i = 0; i < props.size(); i++) {
		const ServerParameter &s = server[i];
		const PropertyInfo &pi = props[i];
		const String name = "instance_shader_parameters/" + String(s.info.name);
		CHECK(pi.name == name);
		CHECK(pi.type == s.info.type);
		CHECK(pi.hint == s.info.hint);
		CHECK(pi.hint_string == s.info.hint_string);
		const bool set = p_set_names.has(String(s.info.name));
		const bool has_def = s.default_value.get_type() != Variant::NIL;
		const uint32_t usage = set ? (PROPERTY_USAGE_EDITOR | PROPERTY_USAGE_STORAGE | (has_def ? (PROPERTY_USAGE_CHECKABLE | PROPERTY_USAGE_CHECKED) : 0)) : (PROPERTY_USAGE_EDITOR | (has_def ? PROPERTY_USAGE_CHECKABLE : 0));
		CHECK(pi.usage == usage);
		CHECK(p_node->property_get_revert(name) == s.default_value);
		CHECK(p_node->get(name) == RS::get_singleton()->instance_geometry_get_shader_parameter(p_node->get_instance(), s.info.name));
	}
	for (const String &n : p_set_names) {
		CHECK(p_node->get_instance_shader_parameter(n) == RS::get_singleton()->instance_geometry_get_shader_parameter(p_node->get_instance(), n));
	}
}

static const char *SHADER_TYPES = R"(shader_type spatial;
instance uniform int team : hint_range(0, 7) = 3;
instance uniform vec3 glow : source_color;
instance uniform bool lit = true;
instance uniform float damage = 0.75;
void fragment() { ALBEDO = glow * float(team) * damage * float(lit); }
)";

static const char *SHADER_GLOBAL = R"(shader_type spatial;
global uniform vec4 command_test_missing_global;
instance uniform float heat = 2.0;
void fragment() { ALBEDO = command_test_missing_global.rgb * heat; }
)";

static const char *SHADER_BROKEN = R"(shader_type spatial;
instance uniform float heat = 2.0;
void fragment() { ALBEDO = vec3(heat) }
)";

static const char *SHADER_CANVAS = R"(shader_type canvas_item;
void fragment() { COLOR = vec4(1.0); }
)";

static const char *SHADER_INCLUDED_MACRO = R"(shader_type spatial;
#define DECLARE(type, name, value) instance uniform type name = value;
DECLARE(float, rust, 0.125)
void fragment() { ALBEDO = vec3(rust); }
)";

TEST_CASE("[SceneTree][GeometryInstance3D] Instance shader parameters worked out on the node match the RenderingServer") {
	Window *root = SceneTree::get_singleton()->get_root();
	Ref<ArrayMesh> mesh = make_array_mesh(3);
	MeshInstance3D *mi = memnew(MeshInstance3D);
	root->add_child(mi);
	Vector<String> set;

	check_matches_server(mi, set, "fresh, no mesh");
	mi->set_mesh(mesh);
	check_matches_server(mi, set, "mesh without materials");

	Ref<ShaderMaterial> a = make_material(SHADER_DAMAGE_TINT);
	Ref<ShaderMaterial> h = make_material(SHADER_HEAT);
	Ref<ShaderMaterial> t = make_material(SHADER_TYPES);
	mesh->surface_set_material(0, a);
	check_matches_server(mi, set, "mesh surface material");
	mesh->surface_set_material(2, t);
	check_matches_server(mi, set, "two mesh surface materials, first declaring a name wins");
	mi->set_surface_override_material(1, h);
	check_matches_server(mi, set, "surface override material");
	mi->set_instance_shader_parameter("damage", 0.25);
	mi->set_instance_shader_parameter("team", 5);
	set.push_back("damage");
	set.push_back("team");
	check_matches_server(mi, set, "values set");

	mi->set_material_override(h);
	check_matches_server(mi, set, "material override hides the surfaces");
	mi->set_material_overlay(t);
	check_matches_server(mi, set, "material overlay");
	mi->set_material_override(Ref<Material>());
	mi->set_material_overlay(Ref<Material>());
	check_matches_server(mi, set, "override and overlay cleared");

	// In-place changes of materials and shaders in use.
	a->get_shader()->set_code(SHADER_HEAT);
	check_matches_server(mi, set, "shader code changed in place");
	a->get_shader()->set_code(SHADER_DAMAGE_TINT);
	check_matches_server(mi, set, "shader code changed back");
	Ref<Shader> other;
	other.instantiate();
	other->set_code(SHADER_INCLUDED_MACRO);
	a->set_shader(other);
	check_matches_server(mi, set, "material shader swapped, instance uniform from a macro");
	a->set_shader(Ref<Shader>());
	check_matches_server(mi, set, "material without shader");
	a->set_next_pass(h);
	check_matches_server(mi, set, "next pass of a material without shader is not followed");
	a->set_shader(make_material(SHADER_PLAIN)->get_shader());
	check_matches_server(mi, set, "next pass followed");
	Ref<Shader> empty;
	empty.instantiate();
	a->set_shader(empty);
	check_matches_server(mi, set, "shader with no code");
	empty->set_code(SHADER_TYPES);
	check_matches_server(mi, set, "shader given code later");

	// Shaders and materials the node cannot read: the server is asked, the results still match.
	a->set_shader(make_material(SHADER_GLOBAL)->get_shader());
	check_matches_server(mi, set, "global uniform (server asked)");
	a->set_shader(make_material(SHADER_BROKEN)->get_shader());
	check_matches_server(mi, set, "code that does not compile");
	a->set_shader(make_material(SHADER_CANVAS)->get_shader());
	check_matches_server(mi, set, "canvas_item shader (server asked)");
	Ref<StandardMaterial3D> standard;
	standard.instantiate();
	mesh->surface_set_material(0, standard);
	check_matches_server(mi, set, "StandardMaterial3D");
	standard->set_next_pass(make_material(SHADER_HEAT));
	check_matches_server(mi, set, "StandardMaterial3D with next pass (server asked)");

	// Value history the server keeps.
	mi->set_instance_shader_parameter("damage", Variant());
	set.erase("damage");
	check_matches_server(mi, set, "value reset");
	mi->set_material_override(make_material(SHADER_TYPES));
	check_matches_server(mi, set, "override after reset");
	mi->set_material_override(Ref<Material>());

	// Surface count changes.
	Ref<BoxMesh> box;
	box.instantiate();
	mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, box->get_mesh_arrays());
	mesh->surface_set_material(3, make_material(SHADER_INCLUDED_MACRO));
	check_matches_server(mi, set, "surface added");
	mi->set_mesh(make_array_mesh(1));
	check_matches_server(mi, set, "other mesh");
	mi->set_mesh(Ref<Mesh>());
	check_matches_server(mi, set, "mesh cleared (server asked: it keeps the last uniforms)");

	// Duplicates of a node with values, in and out of the tree.
	mi->set_mesh(mesh);
	mi->set_instance_shader_parameter("damage", 0.5);
	set.push_back("damage");
	MeshInstance3D *dup = Object::cast_to<MeshInstance3D>(mi->duplicate());
	check_matches_server(dup, set, "duplicate");
	root->add_child(dup);
	check_matches_server(dup, set, "duplicate in tree");

	memdelete(dup);
	memdelete(mi);
}

TEST_CASE("[SceneTree][GeometryInstance3D] Listing and duplicate() on a loader thread need no RenderingServer round trip") {
	// In the "safe" thread model a RenderingServer query from another thread waits until the main
	// thread flushes the server's command queue. Here the main thread makes no server call until
	// the task is done, so a query would hold the task back.
	Ref<ArrayMesh> mesh = make_array_mesh(2);
	mesh->surface_set_material(0, make_material(SHADER_DAMAGE_TINT));
	mesh->surface_set_material(1, make_material(SHADER_TYPES));
	MeshInstance3D *tmpl = memnew(MeshInstance3D);
	tmpl->set_mesh(mesh);
	tmpl->set_instance_shader_parameter("damage", 0.125);
	tmpl->set_instance_shader_parameter("tint", Color(1, 0, 0, 1));
	tmpl->set_instance_shader_parameter("team", 6);
	// Parse the shaders and let the server catch up first, as a loaded template would be.
	instance_parameter_properties(tmpl);
	const Vector<PropertyInfo> expected = instance_parameter_properties(tmpl);

	// Several loaders copy the same template at once, so the template is read from four threads.
	static constexpr int LOADERS = 4;
	struct Work {
		MeshInstance3D *tmpl = nullptr;
		Vector<PropertyInfo> listed[LOADERS];
		Vector<MeshInstance3D *> copies[LOADERS];
	} work;
	work.tmpl = tmpl;

	auto job = [](void *p_work, uint32_t p_index) {
		Work *w = static_cast<Work *>(p_work);
		w->listed[p_index] = instance_parameter_properties(w->tmpl);
		for (int i = 0; i < 8; i++) {
			w->copies[p_index].push_back(Object::cast_to<MeshInstance3D>(w->tmpl->duplicate()));
		}
	};
	WorkerThreadPool::GroupID id = WorkerThreadPool::get_singleton()->add_native_group_task(job, &work, LOADERS, LOADERS, true, "GeometryInstance3D loader-thread listing");

	bool done_alone = false;
	const uint64_t start = OS::get_singleton()->get_ticks_msec();
	while (OS::get_singleton()->get_ticks_msec() - start < 5000) {
		if (WorkerThreadPool::get_singleton()->is_group_task_completed(id)) {
			done_alone = true;
			break;
		}
		OS::get_singleton()->delay_usec(1000);
	}
	// If the task is waiting on the server, let it finish before checking.
	while (!WorkerThreadPool::get_singleton()->is_group_task_completed(id)) {
		RS::get_singleton()->global_shader_parameter_get_list();
		OS::get_singleton()->delay_usec(1000);
	}
	WorkerThreadPool::get_singleton()->wait_for_group_task_completion(id);

	CHECK_MESSAGE(done_alone, "The task needed the main thread to answer RenderingServer queries.");
	for (int loader = 0; loader < LOADERS; loader++) {
		CHECK(same_properties(work.listed[loader], expected));
		REQUIRE(work.copies[loader].size() == 8);
		for (MeshInstance3D *copy : work.copies[loader]) {
			CHECK(double(copy->get_instance_shader_parameter("damage")) == doctest::Approx(0.125));
			CHECK(Color(copy->get_instance_shader_parameter("tint")) == Color(1, 0, 0, 1));
			CHECK(int(copy->get_instance_shader_parameter("team")) == 6);
			CHECK(same_properties(instance_parameter_properties(copy), expected));
			memdelete(copy);
		}
	}
	memdelete(tmpl);
}

} // namespace TestGeometryInstance3D

#endif // _3D_DISABLED
