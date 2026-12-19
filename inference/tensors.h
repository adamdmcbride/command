// Shared MLX primitives. The checkpoint is data only. No external code or network.
#pragma once
#include <mlx/mlx.h>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include <unordered_map>

namespace shape {
namespace mx = mlx::core;
using A = mx::array;
using std::string;
using std::to_string;
using std::vector;
using Weights = std::unordered_map<string, A>;
inline A noise(const mx::Shape &size, uint64_t seed) {
    return mx::random::normal(size, mx::float32, 0.f, 1.f, mx::random::key(seed));
}
inline A half(const A &x) { return astype(x, mx::float16); }
inline A fp(const A &x) { return astype(x, mx::float32); }
inline A silu(const A &x) { return x * sigmoid(x); }
inline A gelu(const A &x, bool approximate = false) {
    auto f = fp(x);
    auto y = approximate ? tanh(0.79788456f * (f + 0.044715f * f * f * f)) : erf(f * 0.70710678f);
    return astype(f * 0.5f * (1.f + y), x.dtype());
}
inline A norm(const A &x, float eps = 1e-6f) { return mx::fast::layer_norm(x, {}, {}, eps); }
inline A heads(const A &x, int count) {
    return transpose(reshape(x, {x.shape(0), x.shape(1), count, -1}), {0, 2, 1, 3});
}
inline A attend(const A &q, const A &k, const A &v) {
    auto x = mx::fast::scaled_dot_product_attention(q, k, v, 1.f / std::sqrt(float(q.shape(-1))));
    return reshape(transpose(x, {0, 2, 1, 3}), {q.shape(0), q.shape(2), -1});
}
inline A time_vector(float t, float period) {
    auto a = mx::arange(128, mx::float32) * (-std::log(period) / 128.f);
    auto arg = exp(a) * t;
    return reshape(mx::concatenate({cos(arg), sin(arg)}, 0), {1, 1, 256});
}
struct Net {
    const Weights &w;
    string prefix;
    const A &get(const string &key) const {
        auto it = w.find(prefix + key);
        if (it == w.end())
            throw std::runtime_error("Missing tensor " + prefix + key);
        return it->second;
    }
    A linear(const A &x, const string &p) const {
        auto y = matmul(x, transpose(get(p + ".weight")));
        auto b = w.find(prefix + p + ".bias");
        return b == w.end() ? y : y + b->second;
    }
    A ln(const A &x, const string &p, float eps = 1e-6f) const {
        return mx::fast::layer_norm(x, get(p + ".weight"), get(p + ".bias"), eps);
    }
};
} // namespace shape
