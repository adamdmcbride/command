#pragma once
#include "trellis.h"
#include <algorithm>
namespace shape {
// Regular order-256 Hadamard transform used by ConvRot. H is symmetric,
// H*H=I, so decode once per layer rather than rotating every input.
inline A rotation() {
    vector<float> entries;
    for (int i = 0; i < 256; ++i)
        for (int j = 0; j < 256; ++j) {
            float a = 1.f / 16;
            for (int b = 0; b < 8; b += 2)
                if ((((i ^ j) >> b) & 3) == 3)
                    a = -a;
            entries.push_back(a);
        }
    return A(entries.begin(), {256, 256}, mx::float32);
}
inline Weights pixal_weights(const string &file, const string &stage) {
    auto all = mx::load_safetensors(file).first;
    auto prefix = "model." + stage + ".";
    auto h = rotation();
    Weights out;
    for (auto &[k, v] : all) {
        if (!k.starts_with(prefix) || k.ends_with("weight_scale") || k.ends_with("comfy_quant"))
            continue;
        auto name = k.substr(prefix.size());
        auto data = v;
        if (v.dtype() == mx::int8) {
            auto scale = all.at(k + "_scale");
            if (v.ndim() != 2 || v.shape(-1) % 256 != 0)
                throw std::runtime_error("Unexpected ConvRot matrix");
            data = bf(reshape(matmul(reshape(fp(v), {-1, 256}), h), v.shape()) * scale);
            eval(data);
        }
        out.emplace(name, data);
    }
    return out;
}

// Single front camera. Coordinates are normalized to the whole voxel cube,
// with replicated border samples outside the image, as in the training grid.
inline std::pair<A, A> projection(int side, const vector<Coord> &xyz, int res, int image_size,
                                  float fov = 20.f) {
    int n = int(xyz.size());
    float f = .5f / std::tan(fov * std::numbers::pi_v<float> / 360.f);

    vector<int> indices;
    vector<float> weights;
    for (auto &p : xyz) {
        float scale = f / (f - (float(p[2]) / (res - 1) - .5f));
        auto at = [&](float value) {
            return std::clamp((.5f + value * scale + .5f / image_size) * side - .5f, 0.f, float(side - 1));
        };
        float x = at(float(p[0]) / (res - 1) - .5f), y = at(.5f - float(p[1]) / (res - 1));
        int u = int(x), v = int(y);
        for (int i = 0; i < 4; ++i) {
            int a = u + (i & 1), b = v + i / 2;
            indices.push_back(std::min(b, side - 1) * side + std::min(a, side - 1));
            weights.push_back((1 - std::abs(x - a)) * (1 - std::abs(y - b)));
        }
    }
    return {A(indices.begin(), {n, 4}, mx::int32), A(weights.begin(), {n, 4, 1}, mx::float32)};
}
inline A project_features(const A &map, const vector<Coord> &xyz, int res, int image_size) {
    auto [idx, weights] = projection(int(std::sqrt(map.shape(1))), xyz, res, image_size);
    return bf(sum(fp(take(map, idx, 1)) * weights, 2));
}

// NAF's image guidance at the four projected pixels per token. The other
// high-resolution attention outputs are never read, so don't allocate them.
struct Neighborhood : Net {
    A conv(A x, const string &p) const {
        auto w = transpose(get(p + ".weight"), {0, 2, 3, 1});
        if (w.shape(1) == 3) {
            int side = x.shape(1);
            vector<int> mirror{1};
            for (int i = 0; i < side; ++i)
                mirror.push_back(i);
            mirror.push_back(side - 2);
            A idx(mirror.begin(), {side + 2}, mx::int32);
            x = take(take(x, idx, 1), idx, 2);
        }
        return mx::conv2d(x, w) + get(p + ".bias");
    }
    A branch(const A &rgb, const string &p) const {
        auto x = conv(rgb, p + ".0");
        for (int i = 1; i <= 2; ++i)
            for (int j = 1; j <= 2; ++j) {
                auto b = p + "." + to_string(i) + ".";
                auto n = b + "norm" + to_string(j);
                auto g = reshape(fp(x), {-1, 8, 16});
                auto axes = std::vector<int>{0, 2};
                auto centered = g - mean(g, axes, true);
                auto y = centered * rsqrt(mean(square(centered), axes, true) + 1e-5f);
                x = half(reshape(y, x.shape())) * get(n + ".weight") + get(n + ".bias");
                x = conv(silu(x), b + "conv" + to_string(j));
                eval(x);
            }
        return x;
    }
    A sample(const A &pixels, const A &patches, const vector<Coord> &xyz, int res, int side) const {
        int input = pixels.shape(1), factor = input / side;
        auto rgb = half(fp(pixels) * A({.229f, .224f, .225f}) + A({.485f, .456f, .406f}));
        auto q = concatenate({branch(rgb, "encoder"), branch(rgb, "sem_encoder")}, 3);
        if (factor != 1)
            q = mean(reshape(q, {side, factor, side, factor, 256}), vector<int>{1, 3});
        auto grid = (mx::arange(side, mx::float32) * 2.f + 1.f) / float(side) - 1.f;
        auto angle = expand_dims(grid, 1) * 6.283185307f / fp(get("rope.periods"));
        auto y = broadcast_to(reshape(angle, {side, 1, 16}), {side, side, 16});
        auto a = concatenate({y, transpose(y, {1, 0, 2})}, 2);
        a = reshape(concatenate({a, a}, 2), {side * side, 1, 64});
        q = reshape(q, {-1, 4, 64});
        auto pair = split(q, 2, 2);
        q = half(q * cos(a) + concatenate({-pair[1], pair[0]}, 2) * sin(a));
        int low = input / 16, d = side / low;
        auto k = mean(reshape(q, {low, d, low, d, 4, 64}), vector<int>{1, 3});
        k = concatenate({reshape(k, {-1, 4, 64}), mx::zeros({1, 4, 64}, mx::float16)}, 0);
        auto v = concatenate({reshape(half(patches), {-1, 4, 256}), mx::zeros({1, 4, 256}, mx::float16)}, 0);
        auto [idx, wt] = projection(side, xyz, res, input);
        eval(q, k, v, idx, wt);
        vector<A> results;
        for (int start = 0; start < int(xyz.size()); start += 128) {
            int n = std::min(int(xyz.size()) - start, 128);
            vector<int> around;
            around.reserve(n * 4 * 81);
            for (int j = 0; j < n * 4; ++j) {
                int pixel = idx.data<int>()[4 * start + j];
                int u = pixel % side / d, b = pixel / side / d;
                for (int row = b - 4; row <= b + 4; ++row)
                    for (int col = u - 4; col <= u + 4; ++col)
                        around.push_back(row < 0 || row >= low || col < 0 || col >= low ? low * low
                                                                                        : row * low + col);
            }
            A ids(around.begin(), {4 * n, 81}, mx::int32);
            auto qi = take(q, reshape(slice(idx, {start, 0}, {start + n, 4}), {-1}), 0);
            auto keys = transpose(take(k, ids, 0), {0, 2, 3, 1});
            auto values = transpose(take(v, ids, 0), {0, 2, 1, 3});
            auto probs = softmax(fp(matmul(expand_dims(qi, 2), keys)) * .125f, -1);
            auto features = reshape(matmul(half(probs), values), {n, 4, 1024});
            results.push_back(bf(sum(features * slice(wt, {start, 0, 0}, {start + n, 4, 1}), 1)));
            eval(results.back());
        }
        return expand_dims(concatenate(results, 0), 0);
    }
};
} // namespace shape
