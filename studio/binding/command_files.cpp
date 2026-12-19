// Turns a game's art and sound into what the engine loads, and packs games. Run by CommandDriver with COMMAND_JOB, a JSON file:
// {"import": [{"place": "res://a.png", "from": "/path/a.png", "to": "res://.godot/imported/...", "stamp": "..."}]} or
// {"pack": "/path/game.pck", "files": [["res://a", "/path/a"], ...]}. What goes wrong is printed as an ERROR line.
#include "command_model.h"
#include "command_surface.h"

#include <vector>

#include <godot_cpp/classes/audio_stream_mp3.hpp>
#include <godot_cpp/classes/audio_stream_ogg_vorbis.hpp>
#include <godot_cpp/classes/audio_stream_wav.hpp>
#include <godot_cpp/classes/config_file.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/font_file.hpp>
#include <godot_cpp/classes/gltf_document.hpp>
#include <godot_cpp/classes/gltf_mesh.hpp>
#include <godot_cpp/classes/gltf_state.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/importer_mesh.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/pck_packer.hpp>
#include <godot_cpp/classes/portable_compressed_texture2d.hpp>
#include <godot_cpp/classes/reg_ex.hpp>
#include <godot_cpp/classes/reg_ex_match.hpp>
#include <godot_cpp/classes/resource_saver.hpp>
#include <godot_cpp/classes/skeleton3d.hpp>
#include <godot_cpp/classes/skin.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

using namespace godot;

// The most any picture is across, when a job says (the Raspberry Pi's GPU holds 7680); 0: as it is.
static int64_t most_across = 0;
// Target jobs keep narrow UI art lossless and preserve normal-map handling.
static int64_t gpu_from = 0;
static bool s3tc = false;
static bool normal_named = false;

// A picture; an svg that says it is enormous, no larger than 4096 across.
static Ref<Image> load(const String &from) {
	Ref<Image> image;
	image.instantiate();
	if (from.get_extension().to_lower() != "svg") {
		if (image->load(from) != OK || image->is_empty()) {
			return Ref<Image>();
		}
		const int64_t across = MAX(image->get_width(), image->get_height());
		if (most_across > 0 && across > most_across) {
			image->resize(MAX(int64_t(1), image->get_width() * most_across / across), MAX(int64_t(1), image->get_height() * most_across / across), Image::INTERPOLATE_LANCZOS);
		}
		return image;
	}
	const PackedByteArray bytes = FileAccess::get_file_as_bytes(from);
	const String text = bytes.get_string_from_utf8();
	double most = 1;
	const Ref<RegEx> sizes = RegEx::create_from_string("\\b(?:width|height)\\s*=\\s*[\"']\\s*([0-9.eE+]+)\\s*(in|cm|mm|pt|pc)?|\\bviewBox\\s*=\\s*[\"'][^\"']*?([0-9.eE+]+)[\\s,]+([0-9.eE+]+)\\s*[\"']");
	const TypedArray<RegExMatch> found = sizes->search_all(text.substr(MAX(int64_t(0), text.find("<svg"))).get_slice(">", 0));
	for (int64_t i = 0; i < found.size(); i++) {
		const Ref<RegExMatch> one = found[i];
		const String unit = one->get_string(2);
		const double pixels = unit == "in" ? 96 : unit == "cm" ? 37.8 : unit == "mm" ? 3.78 : unit == "pt" ? 1.34 : unit == "pc" ? 16 : 1;
		most = MAX(most, MAX(one->get_string(1).to_float() * pixels, MAX(one->get_string(3).to_float(), one->get_string(4).to_float())));
	}
	return image->load_svg_from_buffer(bytes, MIN(1.0, 4096 / most)) == OK && !image->is_empty() ? image : Ref<Image>();
}

static Ref<Resource> picture(const String &from, const Ref<ConfigFile> &note) {
	const Ref<Image> image = load(from);
	if (image.is_null()) {
		return Ref<Resource>();
	}
	// Match the source importer's edge bleed before building the portable mip chain.
	if (image->get_format() == Image::FORMAT_RGBA8 && !normal_named &&
			bool(note->get_value("params", "process/fix_alpha_border", false)) &&
			!bool(note->get_value("params", "process/premult_alpha", false)) &&
			int64_t(note->get_value("params", "compress/normal_map", 0)) != 1) {
		image->fix_alpha_edges();
	}
	// so that it stays clean when it is drawn small
	if (image->get_width() > 1 || image->get_height() > 1) {
		image->generate_mipmaps();
	}
	Ref<PortableCompressedTexture2D> texture;
	texture.instantiate();
	texture->set_keep_compressed_buffer(true);
	if (gpu_from > 0 && MIN(image->get_width(), image->get_height()) >= gpu_from && image->get_format() <= Image::FORMAT_RGBAF) {
		texture->create_from_image(image, s3tc ? PortableCompressedTexture2D::COMPRESSION_MODE_S3TC : PortableCompressedTexture2D::COMPRESSION_MODE_ETC2, normal_named);
		// (a build of the engine without the packer leaves it as it was: then it is kept whole)
		const auto encoded = texture->get_format();
		if (s3tc ? ((encoded >= Image::FORMAT_DXT1 && encoded <= Image::FORMAT_RGTC_RG) || encoded == Image::FORMAT_DXT5_RA_AS_RG)
				 : (encoded >= Image::FORMAT_ETC2_R11 && encoded <= Image::FORMAT_ETC2_RA_AS_RG)) {
			return texture;
		}
		texture.instantiate();
		texture->set_keep_compressed_buffer(true);
	}
	texture->create_from_image(image, PortableCompressedTexture2D::COMPRESSION_MODE_LOSSLESS);
	return texture;
}

// The mesh with coarser triangles to be drawn as it gets small on the screen.
Ref<ArrayMesh> command_levels(const Ref<ArrayMesh> &mesh, const Array &pose) {
	Ref<ImporterMesh> all = ImporterMesh::from_mesh(mesh);
	all->generate_lods(60, 25, pose);
	Ref<ArrayMesh> made = all->get_mesh();
	return made.is_valid() ? made : mesh;
}

static void levels(Node *node, HashMap<uint64_t, Ref<ArrayMesh>> &done) {
	MeshInstance3D *drawn = Object::cast_to<MeshInstance3D>(node);
	Ref<ArrayMesh> mesh = drawn == nullptr ? Ref<Mesh>() : drawn->get_mesh();
	if (mesh.is_valid()) {
		Ref<ArrayMesh> &made = done[mesh->get_instance_id()];
		if (made.is_null()) {
			// on bones, the size that counts is the one its bones give it
			Array pose;
			const Ref<Skin> skin = drawn->get_skin();
			Skeleton3D *bones = Object::cast_to<Skeleton3D>(drawn->get_node_or_null(drawn->get_skeleton_path()));
			for (int i = 0; skin.is_valid() && bones != nullptr && i < skin->get_bind_count(); i++) {
				const String name = skin->get_bind_name(i);
				const int bone = name.is_empty() ? skin->get_bind_bone(i) : bones->find_bone(name);
				pose.push_back((bone >= 0 && bone < bones->get_bone_count() ? bones->get_bone_global_rest(bone) : Transform3D()) * skin->get_bind_pose(i));
			}
			made = command_levels(mesh, pose);
		}
		drawn->set_mesh(made);
	}
	for (int i = 0; i < node->get_child_count(); i++) {
		levels(node->get_child(i), done);
	}
}

static Ref<Resource> model(const String &from) {
	// the engine's reader of fbx is its reader of glTF, changed
	const String kind = from.get_extension().to_lower() == "fbx" ? "FBX" : "GLTF";
	Ref<GLTFDocument> document = ClassDB::instantiate(kind + String("Document"));
	Ref<GLTFState> state = ClassDB::instantiate(kind + String("State"));
	if (document.is_null() || state.is_null() || document->append_from_file(from, state) != OK) {
		return Ref<Resource>();
	}
	Node *root = document->generate_scene(state);
	if (root == nullptr) {
		return Ref<Resource>();
	}
	HashMap<uint64_t, Ref<ArrayMesh>> done;
	levels(root, done);
	Ref<PackedScene> scene;
	scene.instantiate();
	const Error error = scene->pack(root);
	memdelete(root);
	return error == OK ? scene : Ref<PackedScene>();
}

static Ref<Resource> font(const String &from) {
	Ref<FontFile> found;
	found.instantiate();
	return found->load_dynamic_font(from) == OK ? found : Ref<FontFile>();
}

// A picture the engine loads a step of at a time, as it is seen (its StreamedTexture2D). False: it is not to be one.
static bool stream(const String &from, const String &to) {
	const Ref<Image> image = load(from);
	if (image.is_null() || MIN(image->get_width(), image->get_height()) < 1024 || image->get_format() > Image::FORMAT_RGBA8) {
		return false;
	}
	// Stable 4.8 reads each GSTF v1 range directly into Image, without a decoder.
	if (image->generate_mipmaps() != OK) {
		return false;
	}
	const PackedByteArray data = image->get_data();
	if (data.size() > UINT32_MAX) {
		return false;
	}
	const Ref<FileAccess> file = FileAccess::open(to, FileAccess::WRITE);
	if (file.is_null() || !file->store_buffer(String("GSTF").to_ascii_buffer())) {
		return false;
	}
	const int64_t last = image->get_mipmap_count();
	for (int64_t n : { int64_t(1), int64_t(image->get_width()), int64_t(image->get_height()), int64_t(data.size()), int64_t(image->get_format()), last }) {
		file->store_32(n);
	}
	for (int64_t i = 0; i <= last; i++) {
		const int64_t offset = image->get_mipmap_offset(i);
		const int64_t end = i == last ? data.size() : image->get_mipmap_offset(i + 1);
		file->store_32(offset);
		file->store_32(end - offset);
	}
	for (int i = 0; i < 4; i++) { // flags, streaming bounds and reserved word
		file->store_32(0);
	}
	return file->store_buffer(data) && file->get_error() == OK;
}

// `place`: the file in the game; `from`: where it is on the disk.
static bool import_one(const String &place, const String &from, String to, const String &stamp) {
	const String note = place + String(".import");
	Ref<ConfigFile> file;
	file.instantiate();
	file->load(note);
	const String kind = from.get_extension().to_lower();
	Ref<Resource> made;
	String importer;
	if (kind == "wav") {
		made = AudioStreamWAV::load_from_file(from);
		importer = "wav";
	} else if (kind == "ogg") {
		made = AudioStreamOggVorbis::load_from_file(from);
		importer = "oggvorbisstr";
	} else if (kind == "mp3") {
		made = AudioStreamMP3::load_from_file(from);
		importer = "mp3";
	} else if (kind == "ttf" || kind == "otf" || kind == "woff" || kind == "woff2") {
		made = font(from);
		importer = "font_data_dynamic";
	} else if (kind == "glb" || kind == "gltf" || kind == "fbx") {
		made = model(from);
		importer = "scene";
	} else if (gpu_from == 0 && stream(from, to.get_basename() + String(".stex"))) {
		to = to.get_basename() + String(".stex");
		importer = "streamed_texture_2d";
	} else {
		const String stem = from.get_file().get_basename().to_lower();
		normal_named = stem.contains("normal") || stem.ends_with("_n") || stem.ends_with("nrm");
		made = picture(from, file);
		importer = "texture";
	}
	if (importer != "streamed_texture_2d" && (made.is_null() || ResourceSaver::get_singleton()->save(made, to, ResourceSaver::FLAG_COMPRESS) != OK)) {
		return false;
	}
	// the note beside the file that tells the engine what to load in its place; what a Godot editor wrote there stays
	if (file->has_section("remap")) {
		for (const String &key : file->get_section_keys("remap")) {
			if (key.begins_with("path") || key == "metadata" || key == "valid") {
				file->erase_section_key("remap", key);
			}
		}
	}
	file->set_value("remap", "importer", importer);
	file->set_value("remap", "type", importer == "streamed_texture_2d" ? String("StreamedTexture2D") : made->get_class());
	file->set_value("remap", "path", to);
	file->set_value("deps", "source_file", place);
	file->set_value("deps", "dest_files", Array::make(to));
	file->set_value("deps", "command", stamp);
	return file->save(note) == OK;
}

bool command_files(const String &path) {
	const Dictionary job = JSON::parse_string(FileAccess::get_file_as_string(path));
	bool good = true;
	const Array imports = job.get("import", Array());
	most_across = int64_t(job.get("most", 0));
	const String format = job.get("format", "");
	s3tc = format == "s3tc";
	gpu_from = s3tc || format == "etc2" || format == "gpu" ? MAX(int64_t(4), int64_t(job.get("gpu_from", 4))) : int64_t(job.get("etc2", 0));
	DirAccess::make_dir_recursive_absolute("res://.godot/imported");
	for (int i = 0; i < imports.size(); i++) {
		const Dictionary one = imports[i];
		if (!import_one(one["place"], one["from"], one["to"], one["stamp"])) {
			UtilityFunctions::printerr("ERROR: could not read " + String(one["place"]) + ": is the file whole, and what its name says?");
			good = false;
		}
	}
	// surfaces for a Raspberry Pi: {"surfaces": [{"name", "color": [r,g,b,a], "worn", "seed", "side", "folder"}]}, made as ETC2 files in the folder
	const Array surfaces = job.get("surfaces", Array());
	for (int i = 0; i < surfaces.size(); i++) {
		const Dictionary one = surfaces[i];
		const Array c = one["color"];
		DirAccess::make_dir_recursive_absolute(one["folder"]);
		if (CommandSurface::bake(one["name"], Color(double(c[0]), double(c[1]), double(c[2]), double(c[3])), one["worn"], int(one["seed"]), int(one["side"]), one["folder"]).is_empty()) {
			UtilityFunctions::printerr("ERROR: could not bake the surface \"" + String(one["name"]) + "\"");
			good = false;
		}
	}
	if (job.has("pack")) {
		Ref<PCKPacker> packer;
		packer.instantiate();
		good = packer->pck_start(job["pack"]) == OK;
		const Array files = job["files"];
		for (int i = 0; good && i < files.size(); i++) {
			const Array one = files[i];
			good = packer->add_file(one[0], one[1]) == OK;
		}
		good = good && packer->flush() == OK;
	}
	return good;
}
