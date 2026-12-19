#include "detail_file.h"

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/worker_thread_pool.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

using namespace godot;
using namespace command;

static const int EACH = 12, CORNERS = CLUSTER * 3, WIDE = CLUSTER * 3; // three dots a point, and no cluster has more than CLUSTER points
static const int MOST = 1024; // groups in memory of one surface: about 2 million triangles, 160 MB
static const size_t AT_ONCE = 16; // groups read at once
static const uint32_t MARK = 0x31444543, NO_END = 0x7fffffff; // "CED1"

struct Packed { // a point in a file
	float at[3];
	int16_t normal[2];
	float uv[2];
	uint8_t colour[4];
	float angle;
};
static_assert(sizeof(Packed) == 32);

static void fold(const float *n, int16_t *to) { // a direction on an octahedron
	const float sum = std::abs(n[0]) + std::abs(n[1]) + std::abs(n[2]);
	float x = sum > 0 ? n[0] / sum : 0, y = sum > 0 ? n[1] / sum : 1;
	if (n[2] < 0) {
		const float a = (1 - std::abs(y)) * (x < 0 ? -1 : 1), b = (1 - std::abs(x)) * (y < 0 ? -1 : 1);
		x = a, y = b;
	}
	to[0] = int16_t(std::lround(x * 32767));
	to[1] = int16_t(std::lround(y * 32767));
}
static void unfold(const int16_t *from, float *n) {
	float x = from[0] / 32767.0f, y = from[1] / 32767.0f;
	const float z = 1 - std::abs(x) - std::abs(y), t = std::max(-z, 0.0f);
	x += x >= 0 ? -t : t;
	y += y >= 0 ? -t : t;
	const float size = std::sqrt(x * x + y * y + z * z);
	n[0] = x / size, n[1] = y / size, n[2] = z / size;
}

template <class T>
static void write(PackedByteArray &to, const T *from, size_t many) {
	const int64_t at = to.size();
	to.resize(at + many * sizeof(T));
	if (many) {
		memcpy(to.ptrw() + at, from, many * sizeof(T));
	}
}
// Reads what `write` wrote; past the end it says no.
struct Reader {
	const uint8_t *data;
	size_t size, at = 0;
	bool good = true;
	template <class T>
	void read(T *to, size_t many) {
		if (!good || many > (size - at) / sizeof(T)) {
			good = false;
			return;
		}
		if (many) {
			memcpy(to, data + at, many * sizeof(T));
		}
		at += many * sizeof(T);
	}
	template <class T>
	void read(std::vector<T> &to) {
		uint32_t many = 0;
		read(&many, 1);
		if (!good || many > (size - at) / sizeof(T)) {
			good = false;
			return;
		}
		to.resize(many);
		read(to.data(), many);
	}
};
template <class T>
static void write(PackedByteArray &to, const std::vector<T> &from) {
	const uint32_t many = from.size();
	write(to, &many, 1);
	write(to, from.data(), from.size());
}

bool command::save_detail(const String &path, std::vector<Whole> &surfaces) {
	const Ref<FileAccess> file = FileAccess::open(path, FileAccess::WRITE);
	ERR_FAIL_COND_V_MSG(file.is_null(), false, "cannot write " + path);
	file->store_32(MARK);
	file->store_64(0); // where the outline is
	PackedByteArray outline;
	const uint32_t many = surfaces.size();
	write(outline, &many, 1);
	for (Whole &w : surfaces) {
		const Clusters &made = w.outline.made;
		std::vector<Pages::Place> places;
		size_t c = 0;
		int most = 0;
		for (size_t g = 0; g < made.groups.size(); g++) {
			std::vector<uint32_t> counts;
			std::vector<Packed> points;
			std::vector<uint8_t> corners;
			for (; c < made.clusters.size() && made.clusters[c].group == int(g); c++) {
				std::unordered_map<unsigned int, uint8_t> known;
				const uint32_t before = points.size();
				for (int j = 0; j < CORNERS; j++) {
					const unsigned int p = made.corners[c * CORNERS + j];
					const auto found = known.emplace(p, uint8_t(known.size()));
					if (found.second) {
						ERR_FAIL_COND_V(known.size() > size_t(CLUSTER), false);
						const float *from = &w.points[size_t(p) * EACH];
						Packed to = {};
						memcpy(to.at, from, 12);
						fold(from + 3, to.normal);
						memcpy(to.uv, from + 6, 8);
						for (int k = 0; k < 3; k++) {
							to.colour[k] = uint8_t(std::lround(std::min(std::max(from[8 + k], 0.0f), 1.0f) * 255));
						}
						to.angle = from[11];
						points.push_back(to);
					}
					corners.push_back(found.first->second);
				}
				counts.push_back(uint32_t(points.size()) - before);
			}
			most = std::max(most, int(counts.size()));
			const std::vector<uint8_t> small = squeeze(points.data(), points.size(), sizeof(Packed));
			PackedByteArray page;
			write(page, counts);
			write(page, small);
			write(page, corners);
			const PackedByteArray packed = page.compress(FileAccess::COMPRESSION_ZSTD);
			places.push_back({ file->get_position(), uint32_t(packed.size()), uint32_t(page.size()) });
			file->store_buffer(packed);
		}
		const PackedByteArray name = w.outline.material.to_utf8_buffer();
		write(outline, std::vector<uint8_t>(name.ptr(), name.ptr() + name.size()));
		const float box[6] = { float(w.outline.box.position.x), float(w.outline.box.position.y), float(w.outline.box.position.z), float(w.outline.box.size.x), float(w.outline.box.size.y), float(w.outline.box.size.z) };
		const uint32_t bumps = w.outline.bumps, rows = most;
		write(outline, box, 6);
		write(outline, &w.outline.triangles, 1);
		write(outline, &bumps, 1);
		write(outline, &rows, 1);
		write(outline, made.groups);
		write(outline, made.clusters);
		write(outline, w.outline.balls);
		write(outline, w.outline.shade);
		write(outline, places);
	}
	const uint64_t at = file->get_position();
	const PackedByteArray packed = outline.compress(FileAccess::COMPRESSION_ZSTD);
	file->store_32(outline.size());
	file->store_buffer(packed);
	file->seek(4);
	file->store_64(at);
	return file->get_error() == OK;
}

bool command::load_detail(const String &path, std::vector<Outline> &outlines, std::vector<std::shared_ptr<Pages>> &pages) {
	const Ref<FileAccess> file = FileAccess::open(path, FileAccess::READ);
	ERR_FAIL_COND_V_MSG(file.is_null(), false, "no file " + path);
	ERR_FAIL_COND_V_MSG(file->get_32() != MARK, false, path + String(" was not made by CommandDetail.save"));
	file->seek(file->get_64());
	const uint32_t whole = file->get_32();
	const PackedByteArray data = file->get_buffer(file->get_length() - file->get_position()).decompress(whole, FileAccess::COMPRESSION_ZSTD);
	Reader in = { data.ptr(), size_t(data.size()) };
	uint32_t many = 0;
	in.read(&many, 1);
	for (uint32_t i = 0; i < many && in.good; i++) {
		Outline o;
		std::vector<uint8_t> name;
		float box[6] = {};
		uint32_t bumps = 0, rows = 0;
		std::vector<Pages::Place> places;
		in.read(name);
		in.read(box, 6);
		in.read(&o.triangles, 1);
		in.read(&bumps, 1);
		in.read(&rows, 1);
		in.read(o.made.groups);
		in.read(o.made.clusters);
		in.read(o.balls);
		in.read(o.shade);
		in.read(places);
		bool sound = in.good && rows <= 256 && places.size() == o.made.groups.size() && o.balls.size() == o.made.clusters.size() * 4;
		int last = 0;
		for (const auto &c : o.made.clusters) {
			sound = sound && c.group >= last && c.group < int(places.size()) && c.finer < int(places.size()) && c.triangles >= 0 && c.triangles <= CLUSTER;
			last = c.group;
		}
		for (const auto &p : places) {
			sound = sound && p.at < file->get_length() && p.size <= NO_END && p.whole <= NO_END;
		}
		ERR_FAIL_COND_V_MSG(!sound, false, path + String(" is damaged"));
		o.material = String::utf8((const char *)name.data(), name.size());
		o.box = AABB(Vector3(box[0], box[1], box[2]), Vector3(box[3], box[4], box[5]));
		o.bumps = bumps;
		std::vector<bool> roots;
		for (const auto &g : o.made.groups) {
			roots.push_back(g.off >= 1e30f);
		}
		pages.push_back(places.empty() ? nullptr : std::make_shared<Pages>(path, rows, places, roots));
		outlines.push_back(std::move(o));
	}
	ERR_FAIL_COND_V_MSG(!in.good, false, path + String(" is damaged"));
	return true;
}

// On another thread.
void Pages::Job::run(void *data) {
	Job &job = *static_cast<Job *>(data);
	const Ref<FileAccess> file = FileAccess::open(job.path, FileAccess::READ);
	job.points.resize(job.groups.size());
	job.corners.resize(job.groups.size());
	for (size_t i = 0; i < job.groups.size() && file.is_valid(); i++) {
		file->seek(job.places[i].at);
		const PackedByteArray page = file->get_buffer(job.places[i].size).decompress(job.places[i].whole, FileAccess::COMPRESSION_ZSTD);
		Reader in = { page.ptr(), size_t(page.size()) };
		std::vector<uint32_t> counts;
		std::vector<uint8_t> small, corners;
		in.read(counts);
		in.read(small);
		in.read(corners);
		size_t all = 0;
		bool sound = in.good && counts.size() <= size_t(job.rows) && corners.size() == counts.size() * CORNERS;
		for (uint32_t n : counts) {
			sound = sound && n <= uint32_t(CLUSTER);
			all += n;
		}
		if (!sound) {
			continue;
		}
		std::vector<Packed> points(all);
		if (!unsqueeze(small, points.data(), all, sizeof(Packed))) {
			continue;
		}
		PackedByteArray dots, at;
		dots.resize(int64_t(WIDE) * job.rows * 16);
		at.resize(int64_t(CORNERS) * job.rows);
		dots.fill(0);
		at.fill(0);
		float *to = (float *)dots.ptrw();
		size_t from = 0;
		for (size_t c = 0; c < counts.size(); c++) {
			for (uint32_t j = 0; j < counts[c]; j++) {
				const Packed &p = points[from++];
				float *d = to + (c * WIDE + j * 3) * 4;
				memcpy(d, p.at, 12);
				unfold(p.normal, d + 3);
				memcpy(d + 6, p.uv, 8);
				for (int k = 0; k < 3; k++) {
					d[8 + k] = p.colour[k] / 255.0f;
				}
				d[11] = p.angle;
			}
		}
		memcpy(at.ptrw(), corners.data(), corners.size());
		job.points[i] = dots;
		job.corners[i] = at;
	}
	job.done = true;
}

Pages::Pages(const String &from, int most, const std::vector<Place> &where, const std::vector<bool> &roots) :
		path(from), places(where), layers(where.size(), -1), held(where.size()), left(where.size()), root(roots), rows(std::max(most, 1)) {
	Job first;
	first.path = path;
	first.rows = rows;
	for (size_t i = 0; i < places.size(); i++) {
		if (root[i]) {
			first.groups.push_back(i);
			first.places.push_back(places[i]);
		}
	}
	const size_t room = std::min(places.size(), std::min(std::max(size_t(MOST), first.groups.size() * 2), size_t(2048)));
	in.assign(room, -1);
	PackedByteArray none;
	none.resize(int64_t(WIDE) * rows * 16);
	none.fill(0);
	const Ref<Image> dots = Image::create_from_data(WIDE, rows, false, Image::FORMAT_RGBAF, none);
	none.resize(int64_t(CORNERS) * rows);
	const Ref<Image> at = Image::create_from_data(CORNERS, rows, false, Image::FORMAT_R8, none);
	TypedArray<Image> a, b;
	for (size_t i = 0; i < room; i++) {
		a.push_back(dots);
		b.push_back(at);
	}
	points.instantiate();
	points->create_from_images(a);
	corners.instantiate();
	corners->create_from_images(b);
	Job::run(&first);
	for (size_t i = 0; i < first.groups.size(); i++) {
		put(first.groups[i], first.points[i], first.corners[i]);
	}
}
Pages::~Pages() {
	if (task >= 0) {
		WorkerThreadPool::get_singleton()->wait_for_task_completion(task);
	}
}

void Pages::let_go(int group) {
	if (--held[group] == 0) {
		left[group] = frame;
	}
}

void Pages::put(int group, const PackedByteArray &dots, const PackedByteArray &at) {
	if (dots.is_empty() || layers[group] >= 0) {
		return;
	}
	int to = -1;
	for (size_t i = 0; i < in.size(); i++) { // an empty one, or the one let go of longest ago
		if (in[i] < 0) {
			to = i;
			break;
		}
		if (!root[in[i]] && held[in[i]] == 0 && (to < 0 || left[in[i]] < left[in[to]])) {
			to = i;
		}
	}
	if (to < 0) {
		return;
	}
	if (in[to] >= 0) {
		layers[in[to]] = -1;
	}
	in[to] = group;
	layers[group] = to;
	left[group] = frame;
	RenderingServer *rs = RenderingServer::get_singleton();
	rs->texture_2d_update(points->get_rid(), Image::create_from_data(WIDE, rows, false, Image::FORMAT_RGBAF, dots), to);
	rs->texture_2d_update(corners->get_rid(), Image::create_from_data(CORNERS, rows, false, Image::FORMAT_R8, at), to);
	news++;
}

void Pages::step(uint64_t now) {
	if (now == frame) {
		return;
	}
	frame = now;
	if (task >= 0 && job->done) {
		WorkerThreadPool::get_singleton()->wait_for_task_completion(task);
		task = -1;
		for (size_t i = 0; i < job->groups.size(); i++) {
			put(job->groups[i], job->points[i], job->corners[i]);
		}
		job.reset();
	}
	if (task < 0 && !wants.empty()) {
		size_t room = 0;
		for (int g : in) {
			room += g < 0 || (held[g] == 0 && !root[g]);
		}
		std::sort(wants.begin(), wants.end(), [](const auto &a, const auto &b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
		job = std::make_unique<Job>();
		job->path = path;
		job->rows = rows;
		for (const auto &w : wants) { // those that show most first
			if (job->groups.size() >= std::min(room, AT_ONCE)) {
				break;
			}
			if (layers[w.second] < 0 && std::find(job->groups.begin(), job->groups.end(), w.second) == job->groups.end()) {
				job->groups.push_back(w.second);
				job->places.push_back(places[w.second]);
			}
		}
		if (job->groups.empty()) {
			job.reset();
		} else {
			task = WorkerThreadPool::get_singleton()->add_native_task(&Job::run, job.get(), false, "CommandDetail");
		}
	}
	wants.clear();
}

int Pages::many_in() const {
	int out = 0;
	for (int g : in) {
		out += g >= 0;
	}
	return out;
}
