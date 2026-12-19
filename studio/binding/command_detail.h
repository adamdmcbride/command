// Models of millions of triangles: each part of one is drawn as fine as can be seen from where the camera is, and no finer.
#pragma once
#include "detail_hide.h"

#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/shader_material.hpp>

#include <memory>
#include <vector>

class CommandDetail : public godot::Node3D {
	GDCLASS(CommandDetail, godot::Node3D);

public:
	struct Surface; // what every copy of a mesh shares

private:
	struct Part {
		std::shared_ptr<Surface> surface;
		godot::MultiMeshInstance3D *node = nullptr;
		godot::MeshInstance3D *shade = nullptr; // what rays meet
		godot::MultiMeshInstance3D *front = nullptr; // what is drawn where what hides is left out; then `node` is for shadows alone
		std::shared_ptr<command::Hidden> hidden;
		godot::Ref<godot::MultiMesh> copies;
		godot::Ref<godot::Image> list;
		godot::Ref<godot::ImageTexture> shown; // the clusters drawn now
		std::vector<float> cut, ids; // where each cluster drawn is, and which it is, when that is another number
		std::vector<int> held; // groups of a file
		bool hungry = false; // waits for more of it
		int64_t triangles = 0;
	};
	std::vector<Part> parts;
	godot::MeshInstance3D *plain = nullptr; // the model's own mesh with its LODs, drawn instead of clusters (`command/detail/plain`)
	godot::Ref<godot::Mesh> mesh;
	godot::Ref<godot::Material> material;
	godot::String file;
	godot::Transform3D seen_from, seen_at;
	godot::Vector4 seen_by;

	bool mirrors = false; // others than the camera see it, so nothing is left out

	void watch();
	void look(Part &part);
	void make();
	void drop();

protected:
	static void _bind_methods();

public:
	~CommandDetail();
	void _ready() override;
	void _process(double delta) override;
	void set_mesh(const godot::Ref<godot::Mesh> &to);
	godot::Ref<godot::Mesh> get_mesh() const { return mesh; }
	void set_material(const godot::Ref<godot::Material> &to);
	godot::Ref<godot::Material> get_material() const { return material; }
	void set_file(const godot::String &to);
	godot::String get_file() const { return file; }
	static bool save(const godot::Ref<godot::Mesh> &mesh, const godot::String &file);
	int64_t drawn() const;
	int64_t whole() const;
	static int64_t all(godot::Node *under);
};
