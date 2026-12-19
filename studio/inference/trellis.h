// TRELLIS.2 DINOv3, conditional rectified flow and sparse structure decoder.
// Model references: trellmlx (MIT, see LICENSE-trellmlx), Microsoft TRELLIS.2.
#pragma once
#include "tensors.h"
#include <array>
#include <numbers>
namespace shape {
using mx::concatenate;
inline A bf(const A &x) { return astype(x, mx::bfloat16); }
inline A dino3(const string &path, const A &image) {
    auto w = mx::load_safetensors(path).first;
    for (auto &[k, a] : w)
        a = bf(a);
    Net n{w, ""};
    auto p =
        mx::conv2d(bf(image), transpose(n.get("embeddings.patch_embeddings.weight"), {0, 2, 3, 1}), {16, 16});
    int side = p.shape(1), count = side * side;
    p = reshape(p + n.get("embeddings.patch_embeddings.bias"), {1, count, 1024});
    auto x = concatenate({n.get("embeddings.cls_token"), n.get("embeddings.register_tokens"), p}, 1);
    vector<float> phases(5 * 64, 0);
    for (int i = 0; i < count; ++i)
        for (int j = 0; j < 64; ++j) {
            float c = (j % 32 < 16 ? i / side : i % side);
            phases.push_back(2 * std::numbers::pi_v<float> * ((2 * c + 1) / side - 1) *
                             std::pow(100.f, -float(j % 16) / 16));
        }
    A angle(phases.begin(), {1, 1, count + 5, 64}, mx::float32);
    auto co = cos(angle), si = sin(angle);
    auto rotate = [&](const A &q) {
        auto a = split(fp(q), 2, -1);
        return bf(fp(q) * co + concatenate({-a[1], a[0]}, -1) * si);
    };
    for (int i = 0; i < 24; ++i) {
        auto b = "layer." + to_string(i) + ".";
        auto h = n.ln(x, b + "norm1", 1e-5f);
        auto qkv = [&](string field) { return heads(n.linear(h, b + "attention." + field + "_proj"), 16); };
        h = attend(rotate(qkv("q")), rotate(qkv("k")), qkv("v"));
        x = x + n.linear(h, b + "attention.o_proj") * n.get(b + "layer_scale1.lambda1");
        h = gelu(n.linear(n.ln(x, b + "norm2", 1e-5f), b + "mlp.up_proj"));
        x = x + n.linear(h, b + "mlp.down_proj") * n.get(b + "layer_scale2.lambda1");
        if (i % 4 == 3)
            eval(x);
    }
    x = norm(x, 1e-5f);
    eval(x);
    return x;
}

using Coord = std::array<int, 3>;
inline A angles3(const vector<Coord> &points) {
    vector<float> data;
    data.reserve(points.size() * 64);
    for (auto &xyz : points) {
        for (int v : xyz)
            for (int i = 0; i < 21; ++i)
                data.push_back(v * std::pow(10000.f, -float(i) / 21));
        data.push_back(0.f);
    }
    return A(data.begin(), {1, 1, int(points.size()), 64, 1}, mx::float32);
}

struct StructureFlow : Net {
    A phase;
    std::optional<A> projected{};
    std::optional<A> geometry{};
    A rotate(const A &q) const {
        auto h = split(reshape(fp(q), {1, 12, q.shape(2), 64, 2}), 2, -1);
        auto out =
            concatenate({h[0] * cos(phase) - h[1] * sin(phase), h[1] * cos(phase) + h[0] * sin(phase)}, -1);
        return bf(reshape(out, q.shape()));
    }
    A unit(const A &x, const string &k) const {
        return mx::fast::rms_norm(heads(x, 12), {}, 1e-12f) *
               reshape(get(k + "_rms_norm.gamma"), {1, 12, 1, 128});
    }
    A velocity(A x, const A &context, float t, bool negative = false) const {
        auto time = linear(silu(linear(bf(time_vector(t * 1000.f, 10000.f)), "t_embedder.mlp.0")),
                           "t_embedder.mlp.2");
        auto modulation = linear(silu(time), "adaLN_modulation.1");
        if (geometry)
            x = concatenate({x, *geometry}, -1);
        x = linear(bf(x), "input_layer");
        for (int i = 0; i < 30; ++i) {
            auto b = "blocks." + to_string(i) + ".";
            auto a = b + "self_attn.";
            auto c = b + "cross_attn." + (projected ? "cross_attn_block." : "");
            auto m = split(modulation + get(b + "modulation"), 6, -1);
            auto h = norm(x) * (1.f + m[1]) + m[0];
            auto qkv = split(linear(h, a + "to_qkv"), 3, -1);
            auto y = attend(rotate(unit(qkv[0], a + "q")), rotate(unit(qkv[1], a + "k")), heads(qkv[2], 12));
            x = x + linear(y, a + "to_out") * m[2];
            auto q = unit(linear(ln(x, b + "norm2"), c + "to_q"), c + "q");
            auto kv = split(linear(context, c + "to_kv"), 2, -1);
            y = attend(q, unit(kv[0], c + "k"), heads(kv[1], 12));
            y = linear(y, c + "to_out");
            if (projected)
                y = y + linear(negative ? zeros_like(*projected) : *projected, b + "cross_attn.proj_linear");
            x = x + y;
            h = norm(x) * (1.f + m[4]) + m[3];
            x = x + linear(gelu(linear(h, b + "mlp.mlp.0"), true), b + "mlp.mlp.2") * m[5];
            if (i % 3 == 2)
                eval(x);
        }
        return fp(linear(norm(x, 1e-5f), "out_layer"));
    }
    A sample(const A &cond, A x, int steps, float warp, float rescale) const {
        auto sigma = [&](int i) {
            float t = 1.f - float(i) / steps;
            return warp * t / (1.f + (warp - 1) * t);
        };
        for (int i = 0; i < steps; ++i) {
            float t = sigma(i), dt = sigma(i + 1) - t;
            auto v = velocity(x, cond, t);
            eval(v);
            if (rescale > 0 && t >= 0.6f) {
                auto neg = velocity(x, zeros_like(cond), t, true);
                auto cfg = 7.5f * v - 6.5f * neg;
                float s = 1e-5f + 0.99999f * t;
                auto base = x * 0.99999f;
                auto pred = base - cfg * s;
                auto ratio = sqrt(var(base - v * s) / (var(pred) + 1e-12f));
                v = (base - pred * (1.f - rescale + ratio * rescale)) / s;
            }
            x = x + dt * v;
            eval(x);
            std::cerr << "Flow " << i + 1 << "/" << steps << "\n";
        }
        return x;
    }
};

struct Occupancy : Net {
    A conv(const A &x, const string &p) const {
        auto kernel = transpose(get(p + ".weight"), {0, 2, 3, 4, 1});
        return mx::conv3d(x, kernel, {1, 1, 1}, {1, 1, 1}) + get(p + ".bias");
    }
    A block(const A &x, const string &p) const {
        auto h = conv(silu(ln(x, p + ".norm1", 1e-5f)), p + ".conv1");
        return x + conv(silu(ln(h, p + ".norm2", 1e-5f)), p + ".conv2");
    }
    A decode(const A &latent) const {
        auto x = conv(reshape(half(latent), {1, 16, 16, 16, 8}), "input_layer");
        x = block(block(x, "middle_block.0"), "middle_block.1");
        for (int i = 0; i < 8; ++i) {
            string b = "blocks." + to_string(i);
            if (i % 3 != 2)
                x = block(x, b);
            else {
                auto y = conv(x, b + ".conv");
                int n = x.shape(1);
                y = reshape(y, {1, n, n, n, y.shape(-1) / 8, 2, 2, 2});
                x = reshape(transpose(y, {0, 1, 5, 2, 6, 3, 7, 4}), {1, 2 * n, 2 * n, 2 * n, -1});
            }
            eval(x);
        }
        return fp(conv(silu(ln(x, "out_layer.0", 1e-5f)), "out_layer.2"));
    }
};
inline A structure(const string &path, const string &decoder, const A &cond, uint64_t seed, int steps) {
    vector<Coord> coords;
    for (int i = 0; i < 4096; ++i)
        coords.push_back({i / 256, i / 16 % 16, i % 16});
    auto w = mx::load_safetensors(path).first;
    auto noise = shape::noise({1, 4096, 8}, seed);
    auto latent = StructureFlow{{w, ""}, angles3(coords)}.sample(cond, noise, steps, 5.f, 0.7f);
    w.clear();
    w = mx::load_safetensors(decoder).first;
    for (auto &[name, a] : w)
        a = half(a);
    auto grid = mx::contiguous(Occupancy{{w, ""}}.decode(latent));
    eval(grid);
    return grid;
}
} // namespace shape
