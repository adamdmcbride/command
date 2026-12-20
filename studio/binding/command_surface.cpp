// Surfaces in games: a material by name, that needs no pictures and fits any model.
#include "command_surface.h"

#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>

using namespace godot;

extern "C" {
struct Surface;
Surface *cf_make(const char *name, size_t, const double *color, double worn, uint32_t seed, size_t side);
Surface *cf_make_plain(const char *name, size_t, const double *color, double worn, uint32_t seed, size_t side);
void cf_free(Surface *);
double cf_metres(const Surface *);
size_t cf_read(const Surface *, uint32_t which, uint8_t *);
const char *cf_name(size_t, size_t *many);
}

// Whether the graphics chip reads BC7 and BC5. A Raspberry Pi's (V3D) reads neither (and the engine there has no decoder to make them plain again):
// its surfaces are made as plain bytes and packed as ETC2, which it reads at a fraction of the memory.
static bool packed_ok() {
	static const bool ok = RenderingServer::get_singleton()->has_os_feature("bptc") && RenderingServer::get_singleton()->has_os_feature("rgtc");
	return ok;
}

static Ref<Image> plain_image(const PackedByteArray &data, uint32_t which, int side) {
	Ref<Image> image = Image::create_from_data(side, side, false, which == 1 ? Image::FORMAT_RG8 : Image::FORMAT_RGB8, data);
	image->generate_mipmaps();
	return image;
}

// The name a surface is baked under (`ces build pi` makes it, the pack carries it): all that makes one surface unlike another.
static String baked_name(const String &name, const Color &color, double worn, int seed, int side) {
	return (name + color.to_html() + String::num(worn, 4) + "-" + itos(seed) + "-" + itos(side) + "-etc2").validate_filename();
}

// Where those made before are kept: one folder, for this program as it is; another's is thrown away.
static String kept() {
	static String folder;
	if (folder.is_empty()) {
		const String all = "user://surfaces", own = String::num_uint64(FileAccess::get_modified_time(OS::get_singleton()->get_executable_path()));
		folder = all.path_join(own);
		if (!DirAccess::dir_exists_absolute(folder)) {
			for (const String &old : DirAccess::dir_exists_absolute(all) ? DirAccess::get_directories_at(all) : PackedStringArray()) {
				const String at = all.path_join(old);
				for (const String &file : DirAccess::get_files_at(at)) {
					DirAccess::remove_absolute(at.path_join(file));
				}
				DirAccess::remove_absolute(at);
			}
			DirAccess::make_dir_recursive_absolute(folder);
		}
	}
	return folder;
}

static Ref<ORMMaterial3D> dressed(Ref<ImageTexture> pictures[4], double metres) {
	Ref<ORMMaterial3D> material;
	material.instantiate();
	material->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, pictures[0]);
	material->set_feature(BaseMaterial3D::FEATURE_NORMAL_MAPPING, true);
	material->set_texture(BaseMaterial3D::TEXTURE_NORMAL, pictures[1]);
	material->set_feature(BaseMaterial3D::FEATURE_AMBIENT_OCCLUSION, true);
	material->set_texture(BaseMaterial3D::TEXTURE_ORM, pictures[2]);
	if (pictures[3].is_valid()) {
		material->set_feature(BaseMaterial3D::FEATURE_EMISSION, true);
		material->set_texture(BaseMaterial3D::TEXTURE_EMISSION, pictures[3]);
		material->set_emission_energy_multiplier(3);
	}
	material->set_texture_filter(BaseMaterial3D::TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC);
	// laid on from three sides, so a model needs no places for its picture
	material->set_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR, true);
	material->set_uv1_triplanar_blend_sharpness(6); // edges keep to one side's
	const double times = 1.0 / metres;
	material->set_uv1_scale(Vector3(times, times, times));
	return material;
}

// Makes one surface for a graphics chip that reads no BC7 (a Raspberry Pi's), into `folder`; the file's name, or empty when it could not be made.
String CommandSurface::bake(const String &name, const Color &color, double worn, int seed, int side, const String &folder, bool etc2) {
	const CharString n = name.utf8();
	const double own[] = { color.r, color.g, color.b };
	Surface *surface = cf_make_plain(n.get_data(), n.length(), color.a > 0 ? own : nullptr, worn, seed, side);
	if (surface == nullptr) {
		return String();
	}
	const String file_name = baked_name(name, color, worn, seed, side);
	Ref<FileAccess> file = FileAccess::open(folder.path_join(file_name), FileAccess::WRITE);
	if (file.is_null()) {
		cf_free(surface);
		return String();
	}
	file->store_double(cf_metres(surface));
	for (uint32_t i = 0; i < 4; i++) {
		PackedByteArray data;
		data.resize(cf_read(surface, i, nullptr));
		if (!data.is_empty()) {
			cf_read(surface, i, data.ptrw());
			Ref<Image> image = plain_image(data, i, side);
			if (etc2 && (image->compress_from_channels(Image::COMPRESS_ETC2, i == 1 ? Image::USED_CHANNELS_RG : Image::USED_CHANNELS_RGB) != OK || !image->is_compressed())) {
				cf_free(surface);
				return String();
			}
			data = image->get_data();
			file->store_32(uint32_t(image->get_format()) + 1);
		} else {
			file->store_32(0);
		}
		file->store_32(data.size());
		file->store_buffer(data);
	}
	file->store_32(0x53757242);
	cf_free(surface);
	file->flush();
	return file->get_error() == OK ? file_name : String();
}

// Keep map layers on the CPU until CommandGround builds the two texture
// arrays. A regular material needs all four images as individual textures.
static double baked(const String &name, const Color &color, double worn, int seed, int side, Ref<Image> *images, uint32_t count) {
	Ref<FileAccess> file = FileAccess::open(String("res://.command_surfaces/") + baked_name(name, color, worn, seed, side), FileAccess::READ);
	if (file.is_null())
		return 0;
	const double metres = file->get_double();
	for (uint32_t i = 0; i < 4; i++) {
		const uint32_t format = file->get_32();
		const uint32_t many = file->get_32();
		if (many > file->get_length() - file->get_position())
			return 0;
		if (i >= count) {
			file->seek(file->get_position() + many);
			continue;
		}
		const PackedByteArray data = file->get_buffer(many);
		if (format > 0 && format <= Image::FORMAT_MAX) {
			images[i] = Image::create_from_data(side, side, true, Image::Format(format - 1), data);
			if (images[i].is_null() || images[i]->is_empty())
				return 0;
		} else if (format || many || i < 3) {
			return 0;
		}
	}
	return file->get_32() == 0x53757242 && metres > 0 ? metres : 0;
}

static double read_images(const String &name, const Color &color, double worn, int seed, int side, Ref<Image> *images, uint32_t count) {
	if (!packed_ok()) {
		const double ready = baked(name, color, worn, seed, side, images, count);
		if (ready > 0)
			return ready;
		for (uint32_t i = 0; i < count; i++)
			images[i].unref();
	}
	const String place = kept().path_join((name + color.to_html() + String::num(worn, 4) + "-" + itos(seed) + "-" + itos(side) + (packed_ok() ? "" : "-plain")).validate_filename());
	PackedByteArray data[4];
	double metres = 0;
	Ref<FileAccess> file = FileAccess::open(place, FileAccess::READ);
	if (file.is_valid()) {
		metres = file->get_double();
		for (PackedByteArray &one : data) {
			const uint32_t many = file->get_32();
			one = many <= file->get_length() ? file->get_buffer(many) : PackedByteArray();
		}
		if (file->get_32() != 0x53757266) { // not all of it is there
			metres = 0;
		}
	}
	if (metres <= 0) {
		const CharString n = name.utf8();
		const double own[] = { color.r, color.g, color.b };
		Surface *surface = (packed_ok() ? cf_make : cf_make_plain)(n.get_data(), n.length(), color.a > 0 ? own : nullptr, worn, seed, side);
		if (surface == nullptr) {
			String names;
			size_t many = 0;
			for (size_t i = 0; const char *at = cf_name(i, &many); i++) {
				if (many == 0) {
					break;
				}
				names += (i > 0 ? ", " : "") + String::utf8(at, many);
			}
			ERR_FAIL_V_MSG(0, "no surface \"" + name + "\": there are " + names);
		}
		metres = cf_metres(surface);
		for (uint32_t i = 0; i < 4; i++) {
			data[i].resize(cf_read(surface, i, nullptr));
			if (!data[i].is_empty()) {
				cf_read(surface, i, data[i].ptrw());
			}
		}
		cf_free(surface);
		file = FileAccess::open(place, FileAccess::WRITE);
		if (file.is_valid()) {
			file->store_double(metres);
			for (const PackedByteArray &one : data) {
				file->store_32(one.size());
				file->store_buffer(one);
			}
			file->store_32(0x53757266);
		}
	}
	for (uint32_t i = 0; i < count; i++) {
		if (!data[i].is_empty()) {
			// ETC2 sampling does not imply a runtime encoder. Dynamic
			// surfaces without an exported copy keep their original texels.
			images[i] = packed_ok() ? Image::create_from_data(side, side, true, i == 1 ? Image::FORMAT_RGTC_RG : Image::FORMAT_BPTC_RGBA, data[i]) : plain_image(data[i], i, side);
		}
	}
	return metres;
}

CommandSurface::Grain CommandSurface::grain(const String &name) {
	Ref<Image> images[2];
	if (read_images(name, Color(1, 1, 1, 0), 0.5, 1, 1024, images, 2) <= 0)
		return {};
	return { images[0], images[1] };
}

Ref<ORMMaterial3D> CommandSurface::made(const String &name, const Color &color, double worn, int seed, int side) {
	Ref<Image> images[4];
	const double metres = read_images(name, color, worn, seed, side, images, 4);
	if (metres <= 0)
		return {};
	Ref<ImageTexture> pictures[4];
	for (uint32_t i = 0; i < 4; i++) {
		if (images[i].is_valid())
			pictures[i] = ImageTexture::create_from_image(images[i]);
	}
	return dressed(pictures, metres);
}

void CommandSurface::_bind_methods() {
	ClassDB::bind_static_method("CommandSurface", D_METHOD("make", "name", "color", "worn", "seed"), &CommandSurface::make, DEFVAL(Color(0, 0, 0, 0)), DEFVAL(0.3), DEFVAL(1));
}
