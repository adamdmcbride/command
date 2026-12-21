// Checkerboard reconstruction test: synthetic RTS scenes, checked against a full
// 1080p render (PSNR) and compared with 720p upscaled by bilinear and Catmull-Rom.
//   cb_test            the standard table and pass/fail line
//   cb_test --sweep    also try the resolve's variants (history filter, clamp, mix)
//   cb_test --images D write the last frame of each sequence as PPM into D
#include "../next/checkerboard/resolve_ref.h"
#include <cstdio>
#include <cstring>
#include <string>

using namespace cb;

namespace {

constexpr int W = 1920, H = 1080;

double psnr(const std::vector<Vec3> &a, const std::vector<Vec3> &b) {
	double se = 0;
	for (size_t i = 0; i < a.size(); i++) {
		auto d = [](float x, float y) {
			const double e = std::clamp(x, 0.0f, 1.0f) - std::clamp(y, 0.0f, 1.0f);
			return e * e;
		};
		se += d(a[i].r, b[i].r) + d(a[i].g, b[i].g) + d(a[i].b, b[i].b);
	}
	const double mse = se / (3.0 * a.size());
	return mse <= 1e-12 ? 99.0 : 10.0 * std::log10(1.0 / mse);
}

std::vector<Vec3> colors(const std::vector<Shot> &s) {
	std::vector<Vec3> c(s.size());
	for (size_t i = 0; i < s.size(); i++) c[i] = s[i].color;
	return c;
}

// Upscale a w x h image to W x H: 0 bilinear, 1 Catmull-Rom (16 taps), clamp to edge.
std::vector<Vec3> upscale(const std::vector<Vec3> &src, int w, int h, int filter) {
	std::vector<Vec3> out(size_t(W) * H);
	auto at = [&](int x, int y) { return src[size_t(std::clamp(y, 0, h - 1)) * w + std::clamp(x, 0, w - 1)]; };
	auto cr = [](float t, float k[4]) {
		k[0] = t * (-0.5f + t * (1.0f - 0.5f * t));
		k[1] = 1.0f + t * t * (-2.5f + 1.5f * t);
		k[2] = t * (0.5f + t * (2.0f - 1.5f * t));
		k[3] = t * t * (-0.5f + 0.5f * t);
	};
	Scene::parallel_rows(H, [&](int y) {
		for (int x = 0; x < W; x++) {
			const float sx = (x + 0.5f) * w / W - 0.5f, sy = (y + 0.5f) * h / H - 0.5f;
			const int x0 = int(std::floor(sx)), y0 = int(std::floor(sy));
			const float fx = sx - x0, fy = sy - y0;
			Vec3 v;
			if (filter == 0) {
				v = lerp3(lerp3(at(x0, y0), at(x0 + 1, y0), fx), lerp3(at(x0, y0 + 1), at(x0 + 1, y0 + 1), fx), fy);
			} else {
				float kx[4], ky[4];
				cr(fx, kx);
				cr(fy, ky);
				for (int j = 0; j < 4; j++)
					for (int i = 0; i < 4; i++) v = v + at(x0 - 1 + i, y0 - 1 + j) * (kx[i] * ky[j]);
			}
			out[size_t(y) * W + x] = v;
		}
	});
	return out;
}

void write_ppm(const std::string &path, const std::vector<Vec3> &img) {
	FILE *f = std::fopen(path.c_str(), "wb");
	if (!f) return;
	std::fprintf(f, "P6\n%d %d\n255\n", W, H);
	for (const Vec3 &c : img) {
		const unsigned char p[3] = {(unsigned char)(std::clamp(c.r, 0.0f, 1.0f) * 255 + 0.5f),
				(unsigned char)(std::clamp(c.g, 0.0f, 1.0f) * 255 + 0.5f), (unsigned char)(std::clamp(c.b, 0.0f, 1.0f) * 255 + 0.5f)};
		std::fwrite(p, 1, 3, f);
	}
	std::fclose(f);
}

struct Sequence {
	const char *name;
	float pan_x, pan_y;
	bool units_move;
};

struct Variant {
	const char *name;
	Settings s;
};

} // namespace

int main(int argc, char **argv) {
	bool sweep = false;
	std::string images;
	for (int i = 1; i < argc; i++) {
		if (!std::strcmp(argv[i], "--sweep")) sweep = true;
		if (!std::strcmp(argv[i], "--images") && i + 1 < argc) images = argv[++i];
	}
	const Sequence seqs[] = {
			{"still", 0, 0, false},
			{"units", 0, 0, true},
			{"pan 0.5", 0.37f, 0.33f, true},
			{"pan 4", 4.25f, 0, true},
			{"pan 16", 11.7f, 11.7f, true},
	};
	std::vector<Variant> variants;
	Settings checker;
	Settings columns;
	columns.pattern = 1;
	Settings spatial;
	spatial.history = false;
	variants.push_back({"checker", checker});
	variants.push_back({"columns", columns});
	variants.push_back({"checker, no history", spatial});
	if (sweep) {
		Settings v = checker;
		v.hist_filter = 0;
		variants.push_back({"checker, bilinear history", v});
		v = checker;
		v.clamp_moving = false;
		variants.push_back({"checker, unclamped", v});
		v = checker;
		v.clamp_pad = 0;
		variants.push_back({"checker, tight clamp", v});
		v = checker;
		v.clamp_pad = 1.0f;
		variants.push_back({"checker, pad 1", v});
		v = checker;
		v.moving_mix = 0.5f;
		variants.push_back({"checker, mix 0.5", v});
		v = columns;
		v.hist_filter = 0;
		variants.push_back({"columns, bilinear history", v});
	}
	const int frames = 24, warm = 4;
	std::printf("%-26s", "PSNR dB vs 1080p");
	for (const Sequence &q : seqs) std::printf("%10s", q.name);
	std::printf("\n");

	std::vector<std::vector<double>> table(variants.size() + 5, std::vector<double>(std::size(seqs), 0));
	for (size_t si = 0; si < std::size(seqs); si++) {
		Scene scene;
		scene.pan_x = seqs[si].pan_x;
		scene.pan_y = seqs[si].pan_y;
		scene.units_move = seqs[si].units_move;
		std::vector<Frame> state(variants.size());
		std::vector<std::vector<Vec3>> last(variants.size());
		std::vector<Vec3> last_ref, last_bil;
		for (int f = 0; f < frames; f++) {
			const std::vector<Shot> full = scene.render(W, H, f);
			const std::vector<Vec3> ref = colors(full);
			for (size_t vi = 0; vi < variants.size(); vi++) {
				Frame &fr = state[vi];
				Settings s = variants[vi].s;
				s.history = s.history && f > 0;
				pack(full, W, H, f, s.pattern, fr);
				Output out = resolve(fr, s);
				if (f >= warm) table[vi][si] += psnr(out.color, ref) / (frames - warm);
				fr.prev_color = out.color;
				fr.prev_depth = std::move(out.depth);
				if (f == frames - 1) last[vi] = std::move(out.color);
			}
			// 720p: footprint 1.5 (filtered for its own grid) and 1.0 (Godot's mip bias
			// log2(scale) makes 720p sample the 1080p mip). Report each with both filters.
			for (int k = 0; k < 2; k++) {
				const std::vector<Vec3> low = colors(scene.render(1280, 720, f, k == 0 ? 1.5f : 1.0f));
				for (int filter = 0; filter < 2; filter++) {
					std::vector<Vec3> up = upscale(low, 1280, 720, filter);
					if (f >= warm) table[variants.size() + k * 2 + filter][si] += psnr(up, ref) / (frames - warm);
					if (f == frames - 1 && k == 0 && filter == 0) last_bil = std::move(up);
				}
			}
			// The same shaded-pixel budget as the checkerboard: 1358 x 764 = 1.04 M.
			{
				const std::vector<Vec3> low = colors(scene.render(1358, 764, f));
				if (f >= warm) table[variants.size() + 4][si] += psnr(upscale(low, 1358, 764, 1), ref) / (frames - warm);
			}
			if (f == frames - 1) last_ref = ref;
		}
		if (!images.empty()) {
			std::string tag = seqs[si].name;
			for (char &c : tag)
				if (c == ' ' || c == '.') c = '_';
			write_ppm(images + "/" + tag + "_reference.ppm", last_ref);
			write_ppm(images + "/" + tag + "_720p_bilinear.ppm", last_bil);
			for (size_t vi = 0; vi < 2; vi++) write_ppm(images + "/" + tag + "_" + variants[vi].name + ".ppm", last[vi]);
		}
	}
	const char *low_names[5] = {"720p bilinear", "720p Catmull-Rom", "720p bilinear, mip bias", "720p Catmull-Rom, mip bias",
			"764p Catmull-Rom"};
	for (size_t r = 0; r < table.size(); r++) {
		std::printf("%-26s", r < variants.size() ? variants[r].name : low_names[r - variants.size()]);
		for (double v : table[r]) std::printf("%10.2f", v);
		std::printf("\n");
	}
	// Pass: the still scene converges to the reference, and the checkerboard beats the
	// best low-resolution upscale (720p, and 764p at the same pixel count) in every sequence.
	bool pass = table[0][0] >= 99.0;
	for (size_t si = 0; si < std::size(seqs); si++) {
		double best = 0;
		for (size_t r = variants.size(); r < table.size(); r++) best = std::max(best, table[r][si]);
		pass = pass && table[0][si] > best;
	}
	std::printf("shaded pixels: checkerboard %d, 720p %d, 764p %d\n", W * H / 2, 1280 * 720, 1358 * 764);
	std::printf("%s\n", pass ? "CHECKERBOARD PASS" : "CHECKERBOARD FAIL");
	return pass ? 0 : 1;
}
