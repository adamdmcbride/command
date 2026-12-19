#include "icons.h"

#include "icon.gen.h"

#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/time.hpp>

using namespace command;

static Ref<Shader> icon_code;
std::vector<CommandIcons *> CommandIcons::all;
void CommandIcons::forget() { icon_code.unref(); }

// How far inside (above 0) or outside a shape a point is; the shape fills -1..1.
static float inside(int shape, float x, float y) {
	auto polygon = [&](int n, float r, float turn) {
		float a = std::atan2(x, y) + turn, s = float(godot::Math::TAU) / n;
		a -= std::round(a / s) * s;
		return r - std::cos(a) * std::sqrt(x * x + y * y);
	};
	auto box = [&](float px, float py, float w, float h) {
		float qx = std::fabs(px) - w, qy = std::fabs(py) - h;
		return -(std::sqrt(std::max(qx, 0.0f) * std::max(qx, 0.0f) + std::max(qy, 0.0f) * std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f));
	};
	auto leg = [&](float ax, float ay, float bx, float by, float r) { // a thick line
		float t = Math::clamp(((x - ax) * (bx - ax) + (y - ay) * (by - ay)) / ((bx - ax) * (bx - ax) + (by - ay) * (by - ay)), 0.0f, 1.0f);
		return r - std::hypot(x - ax - (bx - ax) * t, y - ay - (by - ay) * t);
	};
	switch (shape) {
		case CommandIcons::CIRCLE: return 0.82f - std::hypot(x, y);
		case CommandIcons::DOT: return 0.55f - std::hypot(x, y);
		case CommandIcons::SQUARE: return box(x, y, 0.72f, 0.72f);
		case CommandIcons::BAR: return box(x, y, 0.85f, 0.32f);
		case CommandIcons::DIAMOND: return polygon(4, 0.66f, float(godot::Math::PI) / 4);
		case CommandIcons::TRIANGLE: y += 0.18f; return polygon(3, 0.52f, float(godot::Math::PI) / 3);
		case CommandIcons::PENTAGON: return polygon(5, 0.72f, float(godot::Math::PI) / 5);
		case CommandIcons::HEXAGON: return polygon(6, 0.74f, 0.0f);
		case CommandIcons::CROSS: return std::max(box(x, y, 0.85f, 0.27f), box(x, y, 0.27f, 0.85f));
		case CommandIcons::CHEVRON: return std::max(leg(-0.7f, -0.35f, 0.0f, 0.4f, 0.24f), leg(0.7f, -0.35f, 0.0f, 0.4f, 0.24f));
		case CommandIcons::SHIELD: return y > 0.0f ? box(x, y - 0.1f, 0.68f, 0.6f) : std::min(0.95f - std::hypot(std::fabs(x) + 0.27f, y), 0.68f - std::fabs(x) + 0.001f);
		case CommandIcons::STAR: {
			float a = std::atan2(x, y), s = float(godot::Math::TAU) / 5, r = std::hypot(x, y);
			a = std::fabs(a - std::round(a / s) * s);
			float px = std::sin(a) * r, py = std::cos(a) * r; // one point of it: from its tip to the dent beside it
			const float tx = 0.0f, ty = 0.92f, dx = std::sin(s / 2) * 0.4f, dy = std::cos(s / 2) * 0.4f;
			float nx = ty - dy, ny = dx - tx, l = std::hypot(nx, ny);
			return -((px - tx) * nx + (py - ty) * ny) / l;
		}
	}
	return -1.0f;
}

static Ref<Image> drawn(int shape, int mark) {
	const int S = 64;
	PackedByteArray px;
	px.resize(S * S * 4);
	for (int y = 0; y < S; y++) {
		for (int x = 0; x < S; x++) {
			float u = ((x + 0.5f) / S * 2 - 1) * 1.25f, v = (1 - (y + 0.5f) / S * 2) * 1.25f;
			float low = shape == CommandIcons::TRIANGLE ? -0.12f : 0.0f; // the mark sits on the shape's middle
			uint8_t *o = px.ptrw() + (y * S + x) * 4;
			o[0] = uint8_t(Math::clamp(inside(shape, u, v) + 0.5f, 0.0f, 1.0f) * 255);
			o[1] = uint8_t(Math::clamp((mark ? inside(mark, u / 0.46f, (v - low) / 0.46f) * 0.46f : -0.5f) + 0.5f, 0.0f, 1.0f) * 255);
			o[2] = 0;
			o[3] = 255;
		}
	}
	Ref<Image> image = Image::create_from_data(S, S, false, Image::FORMAT_RGBA8, px);
	image->generate_mipmaps();
	return image;
}

int CommandIcons::add_shape(int shape, int mark) {
	ERR_FAIL_INDEX_V(shape, SHAPES, -1);
	ERR_FAIL_INDEX_V(mark, SHAPES, -1);
	shapes.push_back(drawn(shape, mark));
	icons.push_back({ false, false, int(shapes.size()) - 1 });
	icons_new = true;
	stir();
	return int(icons.size()) - 1;
}

int CommandIcons::add_picture(const Ref<Image> &picture, bool tinted) {
	ERR_FAIL_COND_V(picture.is_null() || picture->is_empty(), -1);
	Ref<Image> image = picture->duplicate();
	if (image->is_compressed()) {
		image->decompress();
	}
	image->clear_mipmaps();
	image->convert(Image::FORMAT_RGBA8);
	image->resize(64, 64, Image::INTERPOLATE_LANCZOS);
	image->generate_mipmaps();
	pictures.push_back(image);
	icons.push_back({ true, tinted, int(pictures.size()) - 1 });
	icons_new = true;
	stir();
	return int(icons.size()) - 1;
}

CommandIcons::Thing *CommandIcons::thing(int id) {
	int i = id & 0xfffff;
	return id >= 0 && i < int(things.size()) && things[i].used && (things[i].stamp & 0x3ff) == id >> 20 ? &things[i] : nullptr;
}

int CommandIcons::add(int icon, const Vector3 &place, const Color &colour, double across) {
	ERR_FAIL_INDEX_V(icon, int(icons.size()), -1);
	int i;
	if (spare.empty()) {
		i = int(things.size());
		things.emplace_back();
	} else {
		i = spare.back();
		spare.pop_back();
	}
	Thing &t = things[i];
	int stamp = t.stamp;
	t = Thing();
	t.used = true;
	t.stamp = stamp;
	t.icon = icon;
	t.at = place;
	t.colour = colour.srgb_to_linear();
	t.across = across;
	stir();
	return i | (stamp & 0x3ff) << 20;
}
#define THING(id)                               \
	Thing *t = thing(id);                       \
	ERR_FAIL_NULL_MSG(t, "no such thing here"); \
	stir();
void CommandIcons::remove(int id) {
	THING(id)
	t->used = false;
	t->stamp++;
	spare.push_back(id & 0xfffff);
}
void CommandIcons::clear() {
	for (size_t i = 0; i < things.size(); i++) {
		if (things[i].used) {
			remove(int(i) | (things[i].stamp & 0x3ff) << 20);
		}
	}
}
void CommandIcons::set_place(int id, const Vector3 &place) {
	THING(id)
	t->at = place;
}
void CommandIcons::set_places(const PackedInt32Array &ids, const PackedVector3Array &places) {
	ERR_FAIL_COND(ids.size() != places.size());
	for (int i = 0; i < ids.size(); i++) {
		set_place(ids[i], places[i]);
	}
}
void CommandIcons::set_colour(int id, const Color &colour) {
	THING(id)
	t->colour = colour.srgb_to_linear();
}
void CommandIcons::set_icon(int id, int icon) {
	THING(id)
	ERR_FAIL_INDEX(icon, int(icons.size()));
	t->icon = icon;
}
void CommandIcons::set_chosen(int id, bool chosen) {
	THING(id)
	t->chosen = chosen;
}
void CommandIcons::set_size(double v) {
	pixels = v;
	stir();
}
void CommandIcons::set_changeover(double b, double s) {
	ERR_FAIL_COND_MSG(b <= s, "things start turning into icons while they are still big");
	big = b;
	small = s;
	stir();
}
double CommandIcons::get_blend(int id) const {
	const Thing *t = const_cast<CommandIcons *>(this)->thing(id);
	return t ? t->blend : 0.0;
}

float CommandIcons::blend_of(const Eye &eye, const Vector3 &at, float across) const {
	return Math::clamp((big - eye.size_in_pixels(at, across)) / (big - small), 0.0f, 1.0f);
}

void CommandIcons::set_plain(const Object *whose, std::vector<Plain> &&marks) {
	auto at = std::find_if(plain.begin(), plain.end(), [&](const auto &p) { return p.first == whose; });
	if (at == plain.end() && marks.empty()) {
		return;
	}
	if (!marks.empty() && plain_layer < 0) {
		shapes.push_back(drawn(CIRCLE, NONE));
		plain_layer = int(shapes.size()) - 1;
		icons_new = true;
	}
	dirty = true; // and not stir: the crowd knows
	if (marks.empty()) {
		plain.erase(at);
	} else if (at == plain.end()) {
		plain.push_back({ whose, std::move(marks) });
	} else {
		at->second = std::move(marks);
	}
}

static Ref<Texture2DArray> layers_of(const std::vector<Ref<Image>> &images) {
	TypedArray<Image> a;
	for (const Ref<Image> &i : images) {
		a.push_back(i);
	}
	if (images.empty()) {
		Ref<Image> blank = Image::create_empty(4, 4, false, Image::FORMAT_RGBA8);
		a.push_back(blank);
	}
	Ref<Texture2DArray> t;
	t.instantiate();
	t->create_from_images(a);
	return t;
}

void CommandIcons::_notification(int what) {
	if (what == NOTIFICATION_ENTER_TREE) {
		set_process_internal(true);
		set_process_priority(1001);
		all.push_back(this);
		stir();
	}
	if (what == NOTIFICATION_EXIT_TREE) {
		all.erase(std::remove(all.begin(), all.end(), this), all.end());
	}
	if (what != NOTIFICATION_INTERNAL_PROCESS || things.empty() || !is_visible_in_tree()) {
		return;
	}
	Eye eye = Eye::of(this);
	if (!eye.valid) {
		return;
	}
	if (!dirty && !(eye != last)) {
		return;
	}
	uint64_t began = Time::get_singleton()->get_ticks_usec();
	last = eye;
	dirty = false;
	if (!batch.node) {
		if (icon_code.is_null()) {
			icon_code = shader_of(icon_shader);
		}
		look.instantiate();
		look->set_shader(icon_code);
		look->set_render_priority(110); // over the fog of war
		Ref<QuadMesh> quad;
		quad.instantiate();
		batch.make(this, quad, true, true, look);
		batch.node->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
	}
	if (icons_new) {
		look->set_shader_parameter("icons", layers_of(shapes));
		look->set_shader_parameter("pictures", layers_of(pictures));
		icons_new = false;
	}
	batch.begin();
	AABB around;
	auto put = [&](const Vector3 &at, const Color &colour, float blend, float show, const Icon &i, bool chosen) {
		float room = pixels * 0.5f * (eye.flat ? 1.0f : eye.at.distance_to(at)) / eye.pixels;
		if (blend <= 0.0f || !eye.sees(at, room)) {
			return;
		}
		float *f = batch.next();
		Batch::place(f, Transform3D(Basis(), at));
		float b = blend * blend * (3 - 2 * blend);
		f[12] = colour.r, f[13] = colour.g, f[14] = colour.b, f[15] = b * show;
		f[16] = float(i.layer), f[17] = i.picture ? (i.tinted ? 2.0f : 1.0f) : 0.0f, f[18] = chosen ? 1.0f : 0.0f;
		f[19] = pixels * 1.25f * (0.6f + 0.4f * b) * (chosen ? 1.2f : 1.0f);
		around = batch.count == 1 ? AABB(at, Vector3()) : around.expand(at);
	};
	for (int pass = 0; pass < 2; pass++) { // the chosen ones on top
		for (const auto &p : plain) {
			for (const Plain &m : p.second) {
				if (m.chosen == (pass == 1)) {
					put(m.at, m.colour, blend_of(eye, m.at, m.across), m.show, { false, false, plain_layer }, m.chosen);
				}
			}
		}
		for (Thing &t : things) {
			if (t.used && t.chosen == (pass == 1)) {
				t.blend = blend_of(eye, t.at, t.across);
				put(t.at, t.colour, t.blend, 1.0f, icons[t.icon], t.chosen);
			}
		}
	}
	batch.end(around.grow(around.size.length() * 0.1f + 100.0f));
	cost_us = double(Time::get_singleton()->get_ticks_usec() - began);
}

void CommandIcons::_bind_methods() {
	ClassDB::bind_method(D_METHOD("add_shape", "shape", "mark"), &CommandIcons::add_shape, DEFVAL(int(NONE)));
	ClassDB::bind_method(D_METHOD("add_picture", "picture", "tinted"), &CommandIcons::add_picture, DEFVAL(false));
	ClassDB::bind_method(D_METHOD("add", "icon", "place", "colour", "across"), &CommandIcons::add);
	ClassDB::bind_method(D_METHOD("remove", "id"), &CommandIcons::remove);
	ClassDB::bind_method(D_METHOD("clear"), &CommandIcons::clear);
	ClassDB::bind_method(D_METHOD("set_place", "id", "place"), &CommandIcons::set_place);
	ClassDB::bind_method(D_METHOD("set_places", "ids", "places"), &CommandIcons::set_places);
	ClassDB::bind_method(D_METHOD("set_colour", "id", "colour"), &CommandIcons::set_colour);
	ClassDB::bind_method(D_METHOD("set_icon", "id", "icon"), &CommandIcons::set_icon);
	ClassDB::bind_method(D_METHOD("set_chosen", "id", "chosen"), &CommandIcons::set_chosen);
	ClassDB::bind_method(D_METHOD("set_size", "pixels"), &CommandIcons::set_size);
	ClassDB::bind_method(D_METHOD("set_changeover", "big", "small"), &CommandIcons::set_changeover);
	ClassDB::bind_method(D_METHOD("get_blend", "id"), &CommandIcons::get_blend);
	ClassDB::bind_method(D_METHOD("get_drawn"), &CommandIcons::get_drawn);
	ClassDB::bind_method(D_METHOD("get_microseconds"), &CommandIcons::get_microseconds);
	BIND_ENUM_CONSTANT(NONE);
	BIND_ENUM_CONSTANT(CIRCLE);
	BIND_ENUM_CONSTANT(SQUARE);
	BIND_ENUM_CONSTANT(DIAMOND);
	BIND_ENUM_CONSTANT(TRIANGLE);
	BIND_ENUM_CONSTANT(PENTAGON);
	BIND_ENUM_CONSTANT(HEXAGON);
	BIND_ENUM_CONSTANT(SHIELD);
	BIND_ENUM_CONSTANT(CHEVRON);
	BIND_ENUM_CONSTANT(CROSS);
	BIND_ENUM_CONSTANT(STAR);
	BIND_ENUM_CONSTANT(BAR);
	BIND_ENUM_CONSTANT(DOT);
}
