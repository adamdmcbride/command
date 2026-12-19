// CommandGarage's painting: on a model's own pictures, keeping their light and dark; or, where there is none, its materials.
#include "command_garage.h"
#include "command_model.h"

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

using namespace godot;

static float smooth(float low, float high, float x) {
	const float t = Math::clamp((x - low) / (high - low), 0.0f, 1.0f);
	return t * t * (3 - 2 * t);
}

// How much a colour is of the kind of another: a red is any red, a grey one as light.
static float alike(const Color &color, const Color &to) {
	const float s = color.get_s(), v = color.get_v();
	if (to.get_s() < 0.15f || to.get_v() < 0.08f) {
		return (1 - smooth(0.15f, 0.3f, s * MIN(1.0f, v * 4))) * (1 - smooth(0.15f, 0.3f, std::abs(v - to.get_v())));
	}
	float far = std::abs(color.get_h() - to.get_h());
	far = MIN(far, 1 - far) * 360;
	return (1 - smooth(18, 34, far)) * smooth(0.2f, 0.4f, s) * smooth(0.05f, 0.15f, v);
}

static float noise(Vector3 p) {
	const Vector3 low = p.floor();
	p -= low;
	float all = 0;
	for (int i = 0; i < 8; i++) {
		const Vector3 c(i & 1, i >> 1 & 1, i >> 2);
		uint32_t n = uint32_t(int(low.x + c.x)) * 73856093u ^ uint32_t(int(low.y + c.y)) * 19349663u ^ uint32_t(int(low.z + c.z)) * 83492791u;
		n = (n ^ n >> 13) * 1274126177u;
		float much = (n >> 8 & 0xffff) / 65535.0f;
		for (int k = 0; k < 3; k++) {
			const float t = p[k] * p[k] * (3 - 2 * p[k]);
			much *= c[k] > 0 ? t : 1 - t;
		}
		all += much;
	}
	return all;
}

static float share(const Coat &coat, const Vector3 &p) {
	if (coat.kind == Coat::BRUSH) {
		return 1 - smooth(coat.radius * 0.7, coat.radius, p.distance_to(coat.place));
	}
	if (coat.kind == Coat::WEAR) {
		const float one = MAX(coat.box.get_longest_axis_size() / 5, 1e-6);
		const Vector3 q = (p - coat.box.position) / one;
		const float patch = noise(q) * 0.5f + noise(q * 2.7f) * 0.3f + noise(q * 7.1f) * 0.2f;
		const float low = 1 - (p.y - coat.box.position.y) / MAX(coat.box.size.y, 1e-6);
		return 0.85f * smooth(0, 0.3f, patch * 0.8f + low * 0.3f - (1 - coat.much * 0.9f));
	}
	return 1;
}

struct Picture {
	int wide, high;
	std::vector<float> much; // how much of the paint each dot gets
	std::vector<char> others; // dots that also show where it is not to go

	Picture(int wide, int high) :
			wide(wide), high(high), much(size_t(wide) * high), others(size_t(wide) * high) {}

	void add(const Flat &from, const Transform3D &place, const Ref<BaseMaterial3D> &material, const Chosen *chosen, int surface, const Coat &coat) {
		const Vector3 times = material->get_uv1_scale(), by = material->get_uv1_offset();
		for (size_t f = 0; f < from.corners.size() / 3; f++) {
			const int *c = &from.corners[f * 3];
			const bool mine = chosen && chosen->has(surface, f);
			Vector2 at[3];
			Vector3 p[3];
			for (int k = 0; k < 3; k++) {
				const Vector2 uv = from.uv(c[k]);
				at[k] = Vector2((uv.x * times.x + by.x) * wide, (uv.y * times.y + by.y) * high);
				p[k] = place.xform(from.point(c[k]));
			}
			const double area = (at[1] - at[0]).cross(at[2] - at[0]);
			const Vector2 low = at[0].min(at[1]).min(at[2]), top = at[0].max(at[1]).max(at[2]);
			const int left = std::floor(low.x), right = std::floor(top.x), up = std::floor(low.y), down = std::floor(top.y);
			if (right - left > wide * 2 || down - up > high * 2) { // it is laid on many times over
				for (size_t i = 0; i < much.size(); i++) {
					(mine ? much[i] = 1.0f : others[i] = 1);
				}
				continue;
			}
			for (int y = up; y <= down; y++) {
				for (int x = left; x <= right; x++) {
					const Vector2 q(x + 0.5f, y + 0.5f);
					Vector3 b(1, 0, 0);
					if (std::abs(area) > 1e-9) {
						b.y = (q - at[0]).cross(at[2] - at[0]) / area;
						b.z = (at[1] - at[0]).cross(q - at[0]) / area;
						b.x = 1 - b.y - b.z;
						if (b.x < 0 || b.y < 0 || b.z < 0) {
							if (left != right || up != down) {
								continue;
							}
							b = Vector3(1, 1, 1) / 3; // all of it in one dot
						}
					}
					const size_t i = size_t(Math::posmod(y, high)) * wide + Math::posmod(x, wide);
					const float w = mine ? share(coat, p[0] * b.x + p[1] * b.y + p[2] * b.z) : 0;
					(w > 0 ? much[i] = MAX(much[i], w) : others[i] = 1);
				}
			}
		}
	}
	// Most of what is to be painted shows elsewhere too.
	bool shared() const {
		size_t mine = 0, both = 0;
		for (size_t i = 0; i < much.size(); i++) {
			mine += much[i] > 0;
			both += much[i] > 0 && others[i];
		}
		return both * 50 > mine;
	}
	// A little past its edges, where nothing else is, so that no old colour shows at seams.
	void spread() {
		for (int n = 0; n < 4; n++) {
			std::vector<float> was = much;
			for (int y = 0; y < high; y++) {
				for (int x = 0; x < wide; x++) {
					const size_t i = size_t(y) * wide + x;
					if (was[i] > 0 || others[i]) {
						continue;
					}
					for (const auto &[a, b] : { std::pair(-1, 0), { 1, 0 }, { 0, -1 }, { 0, 1 } }) {
						much[i] = MAX(much[i], was[size_t(Math::posmod(y + b, high)) * wide + Math::posmod(x + a, wide)]);
					}
				}
			}
		}
	}
	void paint(const Ref<Image> &image, const Coat &coat, const Color &tint) {
		PackedByteArray data = image->get_data();
		uint8_t *dots = data.ptrw();
		float line[256];
		for (int i = 0; i < 256; i++) {
			line[i] = Color(i / 255.0f, 0, 0).srgb_to_linear().r;
		}
		const auto light = [&](const uint8_t *d) { return line[d[0]] * 0.2126f + line[d[1]] * 0.7152f + line[d[2]] * 0.0722f; };
		double sum = 0, many = 0;
		for (size_t i = 0; i < much.size(); i++) {
			const uint8_t *d = dots + i * 4;
			if (coat.kind == Coat::SWAP && much[i] > 0) {
				much[i] *= alike(Color(d[0] / 255.0f, d[1] / 255.0f, d[2] / 255.0f) * tint, coat.from);
			}
			sum += much[i] * light(d);
			many += much[i];
		}
		if (many < 0.5) {
			return;
		}
		const float mean = sum / many;
		const bool shaded = coat.kind == Coat::PAINT || coat.kind == Coat::SWAP;
		Color to = coat.to.srgb_to_linear();
		const Color own = tint.srgb_to_linear();
		for (int k = 0; k < 3; k++) {
			to[k] = MIN(1.0f, to[k] / MAX(own[k], 0.05f));
		}
		for (size_t i = 0; i < much.size(); i++) {
			if (much[i] <= 0) {
				continue;
			}
			uint8_t *d = dots + i * 4;
			const float shade = shaded ? MIN(2.5f, (light(d) + 0.02f) / (mean + 0.02f)) : 1;
			Color c(line[d[0]], line[d[1]], line[d[2]]);
			c = c.lerp(to * shade, much[i]).linear_to_srgb();
			for (int k = 0; k < 3; k++) {
				d[k] = Math::clamp(int(c[k] * 255 + 0.5f), 0, 255);
			}
		}
		image->set_data(wide, high, false, Image::FORMAT_RGBA8, data);
	}
};

static Ref<Image> image_of(const Ref<Texture2D> &texture) {
	Ref<Image> image = texture.is_valid() ? texture->get_image() : Ref<Image>();
	if (image.is_null() || image->is_empty()) {
		return Ref<Image>();
	}
	image = image->duplicate();
	if (image->is_compressed()) {
		image->decompress();
	}
	image->clear_mipmaps();
	image->convert(Image::FORMAT_RGBA8);
	return image;
}

// The surface's material, its own to change. (One that a shader draws is given a plain one.)
Ref<BaseMaterial3D> CommandGarage::own(MeshInstance3D *mesh, int surface) {
	Ref<BaseMaterial3D> material = mesh->get_active_material(surface);
	material = material.is_valid() ? Ref<BaseMaterial3D>(material->duplicate()) : Ref<BaseMaterial3D>(memnew(StandardMaterial3D));
	mesh->set_surface_override_material(surface, material);
	return material;
}

// The chosen faces of a surface get one to themselves, its last.
void CommandGarage::apart(Chosen &chosen, int surface) {
	Flats all = command_flats(chosen.mesh);
	const std::vector<char> in = chosen.faces[surface];
	std::vector<char> out;
	for (const char one : in) {
		out.push_back(!one);
	}
	all.push_back(all[surface].some(in));
	all[surface] = all[surface].some(out);
	command_wear_mesh(chosen.mesh, command_mesh(all));
	chosen.faces[surface].assign(all[surface].corners.size() / 3, 0);
	chosen.faces.emplace_back(all.back().corners.size() / 3, 1);
}

static Ref<Texture2D> picture_of(MeshInstance3D *mesh, int surface) {
	const Ref<BaseMaterial3D> is = mesh->get_active_material(surface);
	return is.is_valid() ? is->get_texture(BaseMaterial3D::TEXTURE_ALBEDO) : Ref<Texture2D>();
}

static int surfaces(MeshInstance3D *mesh) { return mesh->get_mesh()->get_surface_count(); }

// A picture of its own, where each place on it has its own dots.
static bool bake(Chosen &one) {
	if (one.mesh->get_skin().is_valid()) {
		WARN_PRINT(String(one.mesh->get_name()) + " moves with bones and has no picture of its own to paint on, so it was left as it is");
		return false;
	}
	const Ref<ArrayMesh> mesh = command_mesh(command_flats(one.mesh));
	command_wear_mesh(one.mesh, CommandModel::bake(mesh, mesh));
	one.faces.clear();
	return true;
}

void CommandGarage::coat(const Coat &coat, std::vector<Chosen> chosen, bool again) {
	const bool whole = coat.kind == Coat::PAINT || coat.kind == Coat::SWAP;
	std::set<Ref<Texture2D>> pictures;
	for (Chosen &one : chosen) {
		for (int s = 0; s < surfaces(one.mesh); s++) {
			if (!one.any(s)) {
				continue;
			}
			const Ref<BaseMaterial3D> is = one.mesh->get_active_material(s);
			const bool vertices = is.is_valid() && is->get_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR);
			const Ref<Texture2D> picture = picture_of(one.mesh, s);
			if (picture.is_valid() && (!vertices || coat.kind == Coat::PAINT)) {
				pictures.insert(picture);
			} else if (!whole || (vertices && coat.kind == Coat::SWAP)) {
				if (!again || !bake(one)) {
					break;
				}
				pictures.insert(picture_of(one.mesh, 0));
				break;
			} else if (coat.kind == Coat::SWAP && alike(is.is_valid() ? is->get_albedo() : Color(1, 1, 1), coat.from) < 0.5f) {
				continue;
			} else if (!one.all(s)) {
				apart(one, s); // and then that
			} else {
				const Ref<BaseMaterial3D> made = own(one.mesh, s);
				made->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, false);
				made->set_albedo(Color(coat.to, made->get_albedo().a));
			}
		}
	}
	for (const Ref<Texture2D> &picture : pictures) {
		Ref<Image> image = image_of(picture);
		if (image.is_null()) {
			continue;
		}
		Color tint(1, 1, 1);
		// where the paint goes; and of what is not chosen, where it must not
		const auto draw = [&](bool rest) {
			Picture dots(image->get_width(), image->get_height());
			for (const Part &part : all()) {
				const Chosen *mine = nullptr;
				for (const Chosen &one : chosen) {
					mine = one.mesh == part.mesh ? &one : mine;
				}
				Flats flats;
				for (int s = 0; s < surfaces(part.mesh); s++) {
					if (picture_of(part.mesh, s) != picture || (!rest && !(mine && mine->any(s)))) {
						continue;
					}
					if (flats.empty()) {
						flats = command_flats(part.mesh);
					}
					const Ref<BaseMaterial3D> is = flats[s].material;
					if (mine) {
						tint = is->get_albedo();
					}
					if (flats[s].at[Mesh::ARRAY_TEX_UV] >= 0 && !is->get_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR)) {
						dots.add(flats[s], over(part.mesh), is, mine, s, coat);
					} else if (mine) {
						dots.much.assign(dots.much.size(), 1);
					} else {
						dots.others.assign(dots.others.size(), 1);
					}
				}
			}
			return dots;
		};
		Picture dots = draw(true);
		const bool shared = dots.shared();
		if (shared && !whole) { // places that are to stay show the same dots
			std::vector<Chosen> left;
			for (Chosen &one : chosen) {
				bool on = false;
				for (int s = 0; s < surfaces(one.mesh); s++) {
					on = on || (one.any(s) && picture_of(one.mesh, s) == picture);
				}
				if (on && again && bake(one)) {
					left.push_back(one);
				}
			}
			if (!left.empty()) {
				this->coat(coat, left, false);
			}
			continue;
		}
		std::map<Ref<Material>, Ref<BaseMaterial3D>> made;
		const auto renew = [&](MeshInstance3D *mesh, int s) {
			const Ref<Material> was = mesh->get_active_material(s);
			Ref<BaseMaterial3D> &now = made[was];
			if (now.is_null()) {
				now = was->duplicate();
				now->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, now->get_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR) && coat.kind != Coat::PAINT);
			}
			mesh->set_surface_override_material(s, now);
		};
		if (shared) { // what is chosen gets a copy of the picture
			for (Chosen &one : chosen) {
				for (int s = surfaces(one.mesh) - 1; s >= 0; s--) {
					if (picture_of(one.mesh, s) == picture && one.any(s) && !one.all(s)) {
						apart(one, s);
					}
				}
			}
			dots = draw(false);
			for (Chosen &one : chosen) {
				for (int s = 0; s < surfaces(one.mesh); s++) {
					if (picture_of(one.mesh, s) == picture && one.any(s)) {
						renew(one.mesh, s);
					}
				}
			}
		} else {
			for (const Part &part : all()) {
				for (int s = 0; s < surfaces(part.mesh); s++) {
					if (picture_of(part.mesh, s) == picture) {
						renew(part.mesh, s);
					}
				}
			}
		}
		dots.spread();
		dots.paint(image, coat, tint);
		image->generate_mipmaps();
		const Ref<ImageTexture> fresh = ImageTexture::create_from_image(image);
		for (auto &[was, material] : made) {
			material->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, fresh);
		}
	}
}
