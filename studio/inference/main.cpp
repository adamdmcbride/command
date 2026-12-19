#include "stages.h"
#include "views.h"
#include "hunyuan.h"
#include <png.h>
#include <fstream>
#include <algorithm>
#include <array>
#include <limits>
#include <memory>

namespace shape {
struct Photo {
    int w, h, left, top, width, height;
    vector<unsigned char> rgba;
    explicit Photo(const char *path) {
        png_image im{};
        im.version = PNG_IMAGE_VERSION;
        std::unique_ptr<png_image, decltype(&png_image_free)> guard(&im, png_image_free);
        if (!png_image_begin_read_from_file(&im, path) || im.width > 8192 || im.height > 8192)
            throw std::runtime_error("Expected a PNG of at most 8192 per side");
        w = im.width;
        h = im.height;
        im.format = PNG_FORMAT_RGBA;
        rgba.resize(PNG_IMAGE_SIZE(im));
        if (!png_image_finish_read(&im, nullptr, rgba.data(), 0, nullptr))
            throw std::runtime_error(im.message);
        left = w;
        top = h;
        int right = -1, bottom = -1;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (rgba[4 * (y * w + x) + 3] > 127) {
                    left = std::min(left, x);
                    right = std::max(right, x);
                    top = std::min(top, y);
                    bottom = std::max(bottom, y);
                }
        width = right + 1 - left;
        height = bottom + 1 - top;
        if (width <= 0 || height <= 0)
            throw std::runtime_error("Empty cutout");
    }
    A pixels(int n, float fill) const {
        vector<float> rgb(n * n * 3);
        float scale = n * fill / std::max(width, height);
        int sx = int(width * scale), sy = int(height * scale), ox = (n - sx) / 2, oy = (n - sy) / 2;
        const float mean[] = {0.485f, 0.456f, 0.406f}, sd[] = {0.229f, 0.224f, 0.225f};
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                float fx = left + (x - ox + 0.5f) / scale - 0.5f, fy = top + (y - oy + 0.5f) / scale - 0.5f;
                int x0 = int(std::floor(fx)), y0 = int(std::floor(fy));
                std::array<float, 4> sum{};
                if (x >= ox && x < ox + sx && y >= oy && y < oy + sy) {
                    for (int j = 0; j < 2; ++j)
                        for (int i = 0; i < 2; ++i) {
                            auto off = 4 * (std::clamp(y0 + j, 0, h - 1) * w + std::clamp(x0 + i, 0, w - 1));
                            auto weight = (1 - std::abs(x0 + i - fx)) * (1 - std::abs(y0 + j - fy)) / 255.f;
                            for (int c = 0; c < 4; ++c)
                                sum[c] += rgba[off + c] * weight;
                        }
                }
                for (int c = 0; c < 3; ++c)
                    rgb[3 * (y * n + x) + c] = ((sum[c] - 1) * sum[3] + 1 - mean[c]) / sd[c];
            }
        return half(A(rgb.begin(), {1, n, n, 3}, mx::float32));
    }
};

void texture(Mesh &mesh, int width, int height, const vector<unsigned char> &pixels) {
    png_image im{};
    im.version = PNG_IMAGE_VERSION;
    im.format = PNG_FORMAT_RGB;
    im.width = width;
    im.height = height;
    png_alloc_size_t bytes = 0;
    if (!png_image_write_to_memory(&im, nullptr, &bytes, 0, pixels.data(), 0, nullptr))
        throw std::runtime_error(im.message);
    auto offset = mesh.png.size();
    mesh.png.resize(offset + bytes);
    if (!png_image_write_to_memory(&im, mesh.png.data() + offset, &bytes, 0, pixels.data(), 0, nullptr))
        throw std::runtime_error(im.message);
    mesh.png.resize(offset + bytes);
}

vector<float> hunyuan(const string &path, const Photo &image, uint64_t seed, int steps, int res, bool large) {
    auto w = mx::load_safetensors(path).first;
    bool turbo = w.contains("model.guidance_in.in_layer.weight");
    if (large != turbo)
        throw std::runtime_error("Hunyuan checkpoint variant mismatch");
    std::cerr << "Hunyuan " << (turbo ? "large" : "small") << " DINOv2, " << w.size() << " tensors\n";
    for (auto &[name, a] : w)
        a = half(a);
    auto cond = dino2(w, image.pixels(518, 0.85f));
    eval(cond);
    auto latent = Flow{{w, "model."}}.sample(cond, turbo, steps, seed);
    ShapeVAE vae{{w, "vae."}};
    auto kv = vae.decode(latent);
    mx::clear_cache();
    int n = res + 1;
    vector<float> field(n * n * n);
    for (int start = 0; start < int(field.size()); start += 8192) {
        int len = std::min(8192, int(field.size()) - start);
        vector<float> pts;
        pts.reserve(len * 3);
        for (int i = start; i < start + len; ++i)
            for (int j : {i / (n * n), i / n % n, i % n})
                pts.push_back(1.01f * (2.f * j / res - 1.f));
        auto values = mx::contiguous(vae.field(A(pts.begin(), {1, len, 3}, mx::float32), kv));
        eval(values);
        if (values.shape() != mx::Shape{1, len, 1})
            throw std::runtime_error("Invalid shape decoder channels");
        std::copy_n(values.data<float>(), len, field.data() + start);
    }
    for (auto x : field)
        if (!std::isfinite(x))
            throw std::runtime_error("Nonfinite field");
    auto bounds = std::minmax_element(field.begin(), field.end());
    std::cerr << "SDF " << *bounds.first << " .. " << *bounds.second << ", corner " << field.front() << "\n";
    return field;
}
} // namespace shape

int main(int argc, char **argv) try {
    if (argc != 10)
        throw std::runtime_error(
            "command-shape CHECKPOINT INPUT.png OUTPUT SEED STEPS RESOLUTION FACES GENERATOR PAINT");
    int steps = std::stoi(argv[5]), res = std::stoi(argv[6]);
    if (steps < 2 || steps > 60)
        throw std::runtime_error("Invalid sampling settings");
    mlx::core::set_cache_limit(512ull << 20);
    shape::Photo image(argv[2]);
    std::string name = argv[8];
    auto seed = std::stoull(argv[4]);
    int faces = std::clamp(std::stoi(argv[7]), 500, 200000);
    shape::Mesh mesh;
    if (name == "hunyuan-mini" || name == "hunyuan-turbo") {
        if (res < 32 || res > 256)
            throw std::runtime_error("Invalid Hunyuan grid");
        auto field = shape::hunyuan(argv[1], image, seed, steps, res, name == "hunyuan-turbo");
        mesh = shape::surface(field, res);
        mesh.reduce(faces);
        auto ref = shape::fp(image.pixels(512, .92f)) * shape::A({.229f, .224f, .225f}) +
                   shape::A({.485f, .456f, .406f});
        shape::paint_model(mesh, ref, argv[9], seed, 15);
    } else if (name == "trellis2" || name == "pixal3d") {
        shape::Stages stages{argv[1], name == "pixal3d", steps, seed};
        if (res != 512 && res != 1024)
            throw std::runtime_error("Sparse resolution must be 512 or 1024");
        std::optional<shape::A> high;
        if (res == 1024)
            high = image.pixels(1024, .92f);
        mesh = stages.generate(image.pixels(512, .92f), faces, high);
    } else
        throw std::runtime_error("Unknown native model");
    mesh.write(argv[3]);
    std::cerr << mesh.xyz.size() << " vertices, " << mesh.faces.size() / 3 << " triangles\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << "\n";
    return 1;
}
