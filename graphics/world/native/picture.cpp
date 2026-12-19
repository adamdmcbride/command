#include "picture.h"

#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/json.hpp>

#include <set>

using namespace command;

// A tile out of a picture (four bytes a pixel), its edges drawn out where the picture ends.
static Ref<Image> tile_of(const Ref<Image> &image, int x, int z) {
	const int page = Picture::PAGE, w = image->get_width(), h = image->get_height();
	PackedByteArray from = image->get_data(), to;
	to.resize(page * page * 4);
	const uint8_t *f = from.ptr();
	uint8_t *t = to.ptrw();
	for (int j = 0; j < page; j++) {
		const int sy = Math::clamp(z * Picture::INNER - Picture::RIM + j, 0, h - 1);
		for (int i = 0; i < page; i++) {
			const int sx = Math::clamp(x * Picture::INNER - Picture::RIM + i, 0, w - 1);
			std::memcpy(t + (j * page + i) * 4, f + (int64_t(sy) * w + sx) * 4, 4);
		}
	}
	return Image::create_from_data(page, page, false, Image::FORMAT_RGBA8, to);
}

// The picture, half of it, a quarter ... down to one that fits a tile.
static std::vector<Ref<Image>> all_sizes(const Ref<Image> &image) {
	std::vector<Ref<Image>> out;
	Ref<Image> a = image->duplicate();
	if (a->is_compressed()) {
		a->decompress();
	}
	a->clear_mipmaps();
	a->convert(Image::FORMAT_RGBA8);
	out.push_back(a);
	while (a->get_width() > Picture::INNER || a->get_height() > Picture::INNER) {
		Ref<Image> b = a->duplicate();
		b->resize(std::max(1, (a->get_width() + 1) / 2), std::max(1, (a->get_height() + 1) / 2), Image::INTERPOLATE_BILINEAR);
		out.push_back(b);
		a = b;
	}
	return out;
}

static String name_of(const String &folder, int level, int x, int z) {
	return folder.path_join(String::num_int64(level) + "_" + String::num_int64(x) + "_" + String::num_int64(z) + ".webp");
}

bool Picture::cut(const Ref<Image> &image, const String &folder, double quality) {
	ERR_FAIL_COND_V(image.is_null() || image->is_empty(), false);
	ERR_FAIL_COND_V_MSG(DirAccess::make_dir_recursive_absolute(folder) != OK, false, "the folder could not be made");
	std::vector<Ref<Image>> sizes = all_sizes(image);
	bool good = true;
	for (size_t l = 0; l < sizes.size(); l++) {
		int nx = (sizes[l]->get_width() + INNER - 1) / INNER, nz = (sizes[l]->get_height() + INNER - 1) / INNER;
		std::vector<char> done(size_t(nx) * nz, 0);
		share_out(nx * nz, 2, [&](int i) {
			done[i] = tile_of(sizes[l], i % nx, i / nx)->save_webp(name_of(folder, int(l), i % nx, i / nx), true, quality) == OK;
		});
		for (char d : done) {
			good = good && d;
		}
	}
	Dictionary d;
	d["wide"] = image->get_width();
	d["high"] = image->get_height();
	Ref<FileAccess> f = FileAccess::open(folder.path_join("picture.json"), FileAccess::WRITE);
	ERR_FAIL_COND_V(f.is_null(), false);
	f->store_string(JSON::stringify(d));
	return good;
}

void Picture::settle() {
	for (Job *j : jobs) {
		WorkerThreadPool::get_singleton()->wait_for_task_completion(j->task);
		delete j;
	}
	jobs.clear();
}
Picture::~Picture() { settle(); }

bool Picture::open(const Ref<Image> &image) {
	ERR_FAIL_COND_V(image.is_null() || image->is_empty(), false);
	sizes = all_sizes(image);
	wide = image->get_width(), high = image->get_height();
	return ready();
}
bool Picture::open(const String &from) {
	const String head = from.path_join("picture.json");
	ERR_FAIL_COND_V_MSG(!FileAccess::file_exists(head), false, "no picture there: cut_picture makes one");
	const Dictionary d = JSON::parse_string(FileAccess::get_file_as_string(head));
	wide = d.get("wide", 0), high = d.get("high", 0);
	ERR_FAIL_COND_V_MSG(wide < 1 || high < 1, false, "that is not a cut picture");
	folder = from;
	return ready();
}

bool Picture::ready() {
	top = 0;
	while (int64_t(INNER) << top < std::max(wide, high)) {
		top++;
	}
	held.clear();
	spare.clear();
	for (int i = pages - 1; i >= 0; i--) {
		spare.push_back(i);
	}
	Ref<Image> blank = Image::create(PAGE, PAGE, true, Image::FORMAT_RGBA8);
	TypedArray<Image> all;
	for (int i = 0; i < pages; i++) {
		all.push_back(blank);
	}
	array.instantiate();
	array->create_from_images(all);
	table.unref();
	first = true;
	const Key whole = { top, 0, 0 };
	put(whole, load(whole)); // so there is something to show from the start
	write_table();
	return held[whole] >= 0;
}

void Picture::set_pages(int n) {
	pages = Math::clamp(n, 1, 250);
	if (wide > 0) {
		settle();
		ready();
	}
}

Ref<Image> Picture::load(const Key &k) const {
	Ref<Image> i;
	if (folder.is_empty()) {
		if (k.level < int(sizes.size())) {
			i = tile_of(sizes[k.level], k.x, k.z);
		}
	} else {
		const PackedByteArray b = FileAccess::get_file_as_bytes(name_of(folder, k.level, k.x, k.z));
		i.instantiate();
		if (b.is_empty() || i->load_webp_from_buffer(b) != OK || i->get_width() != PAGE || i->get_height() != PAGE) {
			i.unref();
		}
	}
	if (i.is_valid()) {
		i->convert(Image::FORMAT_RGBA8);
		i->generate_mipmaps();
	}
	return i;
}

bool Picture::put(const Key &k, const Ref<Image> &image) {
	if (image.is_null()) {
		held[k] = -1;
		return false;
	}
	if (spare.empty()) {
		std::set<Key> keep;
		for (const Want &w : wants) {
			keep.insert(w.key);
		}
		for (auto h = held.begin(); h != held.end(); ++h) {
			if (h->second >= 0 && h->first.level != top && !keep.count(h->first)) {
				spare.push_back(h->second);
				held.erase(h);
				break;
			}
		}
		if (spare.empty()) {
			return false;
		}
	}
	held[k] = spare.back();
	spare.pop_back();
	array->update_layer(image, held[k]);
	return true;
}

void Picture::choose(const Key &k, const Eye &eye, const Vector2 &land, float low, float tall, float fine) {
	const float sx = land.x * INNER / wide * float(1 << k.level), sz = land.y * INNER / high * float(1 << k.level);
	const Vector3 a(k.x * sx, low, k.z * sz), b((k.x + 1) * sx, tall, (k.z + 1) * sz);
	const Vector3 near(Math::clamp(eye.at.x, a.x, b.x), Math::clamp(eye.at.y, a.y, b.y), Math::clamp(eye.at.z, a.z, b.z));
	const float away = eye.at.distance_to(near);
	wants.push_back({ k, away });
	// a tile is fine enough while each of its points covers no more than about a pixel
	const float point = std::max(sx, sz) / INNER * eye.pixels / (eye.flat ? 1.0f : std::max(0.01f, away));
	if (k.level == 0 || point <= fine || !eye.sees(a, b)) {
		return;
	}
	for (int i = 0; i < 4; i++) {
		const Key part = { k.level - 1, k.x * 2 + (i & 1), k.z * 2 + (i >> 1) };
		if (exists(part)) {
			choose(part, eye, land, low, tall, fine);
		}
	}
}

bool Picture::step(const Eye &eye, const Vector2 &land, float low, float tall) {
	bool news = false;
	if (first || eye != last) {
		first = false;
		last = eye;
		for (float fine = 1.0f;; fine *= 1.25f) {
			wants.clear();
			choose({ top, 0, 0 }, eye, land, low, tall, fine);
			if (int(wants.size()) <= pages) {
				break;
			}
		}
		// the coarse before the fine, as they stand in for those, and then the nearest
		std::sort(wants.begin(), wants.end(), [](const Want &a, const Want &b) { return a.key.level != b.key.level ? a.key.level > b.key.level : a.away < b.away; });
	}
	WorkerThreadPool *pool = WorkerThreadPool::get_singleton();
	int sent = 0;
	for (size_t i = 0; i < jobs.size() && sent < 2;) {
		Job *j = jobs[i];
		if (!pool->is_task_completed(j->task)) {
			i++;
			continue;
		}
		pool->wait_for_task_completion(j->task);
		news = put(j->key, j->got) || news;
		sent++;
		delete j;
		jobs.erase(jobs.begin() + i);
	}
	missing = 0;
	for (const Want &w : wants) {
		if (held.count(w.key)) {
			continue;
		}
		bool coming = false;
		for (Job *j : jobs) {
			coming = coming || !(j->key != w.key);
		}
		if (coming) {
			continue;
		}
		if (jobs.size() >= 4) {
			missing++;
			continue;
		}
		Job *j = new Job;
		j->key = w.key;
		j->of = this;
		jobs.push_back(j);
		j->task = pool->add_native_task([](void *p) {
			Job *j = (Job *)p;
			j->got = j->of->load(j->key);
		}, j, false);
	}
	if (news) {
		write_table();
	}
	return news;
}

void Picture::write_table() {
	const int nx = (wide + INNER - 1) / INNER, nz = (high + INNER - 1) / INNER;
	PackedByteArray px;
	px.resize(nx * nz * 2);
	uint8_t *o = px.ptrw();
	std::memset(o, 255, px.size());
	for (auto h = held.rbegin(); h != held.rend(); ++h) { // the coarse first, the fine over them
		if (h->second < 0) {
			continue;
		}
		const int l = h->first.level;
		for (int z = h->first.z << l; z < std::min(nz, (h->first.z + 1) << l); z++) {
			for (int x = h->first.x << l; x < std::min(nx, (h->first.x + 1) << l); x++) {
				o[(z * nx + x) * 2] = uint8_t(h->second);
				o[(z * nx + x) * 2 + 1] = uint8_t(l);
			}
		}
	}
	Ref<Image> image = Image::create_from_data(nx, nz, false, Image::FORMAT_RG8, px);
	if (table.is_null()) {
		table = ImageTexture::create_from_image(image);
	} else {
		table->update(image);
	}
}

void Picture::tell(ShaderMaterial *m) const {
	m->set_shader_parameter("picture_pages", array);
	m->set_shader_parameter("picture_table", table);
	m->set_shader_parameter("picture_fit", Vector4(float(wide) / INNER, float(high) / INNER, float(INNER) / PAGE, float(RIM) / PAGE));
	m->set_shader_parameter("pictured", true);
}
