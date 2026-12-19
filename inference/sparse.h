#pragma once
#include "surface.h"
#include "trellis.h"
#include "stats.h"
#include <unordered_set>

namespace shape {
using Lookup = std::unordered_map<int64_t, int>;
inline int64_t key(const Coord &p) { return ((int64_t(p[0]) + 8) * 2048 + p[1] + 8) * 2048 + p[2] + 8; }
inline Lookup lookup(const vector<Coord> &points) {
    Lookup index;
    index.reserve(points.size());
    for (size_t i = 0; i < points.size(); ++i)
        index.emplace(key(points[i]), int(i));
    return index;
}
inline vector<Coord> active(const A &grid) {
    vector<Coord> pts;
    if (grid.shape() != mx::Shape{1, 64, 64, 64, 1})
        throw std::runtime_error("Invalid occupancy tensor");
    const float *values = grid.data<float>();
    for (int x = 0; x < 32; ++x)
        for (int y = 0; y < 32; ++y)
            for (int z = 0; z < 32; ++z) {
                int k = (x * 64 + y) * 128 + 2 * z;
                for (int j = 0; j < 8; ++j)
                    if (values[k + (j & 1) + ((j & 2) ? 64 : 0) + ((j & 4) ? 4096 : 0)] > 0) {
                        pts.push_back({x, y, z});
                        break;
                    }
            }
    std::cerr << "Structure: " << pts.size() << " tokens\n";
    if (pts.empty() || pts.size() > 12000)
        throw std::runtime_error("Invalid or oversized sparse structure");
    return pts;
}

struct Grid {
    vector<Coord> points;
    vector<A> chunks;
    explicit Grid(vector<Coord> p) : points(std::move(p)) {
        auto index = lookup(points);
        int n = int(points.size());
        for (int i = 0; i < n; i += 2048) {
            int size = std::min(2048, n - i);
            vector<int> sites;
            sites.reserve(size * 27);
            for (int j = i; j < i + size; ++j) {
                auto [a, b, c] = points[j];
                for (int x = a - 1; x <= a + 1; ++x)
                    for (int y = b - 1; y <= b + 1; ++y)
                        for (int z = c - 1; z <= c + 1; ++z) {
                            auto it = index.find(key({x, y, z}));
                            sites.push_back(it == index.end() ? n : it->second);
                        }
            }
            chunks.emplace_back(sites.begin(), mx::Shape{size, 27}, mx::int32);
        }
    }
};

struct SparseVAE : Net {
    // Sparse im2col. The sentinel row supplies zeros for absent neighbours.
    A conv(const A &x, const Grid &g, const string &p) const {
        auto in = concatenate({x, mx::zeros({1, x.shape(-1)}, x.dtype())}, 0);
        auto kernel = transpose(reshape(get(p + ".weight"), {-1, 27 * x.shape(-1)}));
        vector<A> result;
        for (const auto &idx : g.chunks) {
            auto cols = reshape(take(in, idx, 0), {idx.shape(0), -1});
            result.push_back(matmul(cols, kernel));
            if (result.size() % 8 == 0)
                eval(result);
        }
        return concatenate(result, 0) + get(p + ".bias");
    }

    A decode(A latent, Grid &g, vector<vector<int>> &guide, bool texture, int side) const {
        auto x = linear(half(reshape(latent, {-1, 32})), "from_latent");
        constexpr int depth[] = {4, 16, 8, 4};
        for (int level = 0; level < 4; ++level) {
            auto prefix = "blocks." + to_string(level) + ".";
            for (int j = 0; j < depth[level]; ++j) {
                auto b = prefix + to_string(j);
                auto h = ln(conv(x, g, b + ".conv"), b + ".norm");
                x = x + linear(silu(linear(h, b + ".mlp.0")), b + ".mlp.2");
                eval(x);
            }
            auto b = prefix + to_string(depth[level]);
            if (!texture) {
                auto scores = mx::contiguous(fp(linear(x, b + ".to_subdiv")));
                eval(scores);
                guide.emplace_back();
                for (size_t i = 0; i < scores.size(); ++i)
                    if (scores.data<float>()[i] > 0)
                        guide.back().push_back(int(i));
            }
            auto &mask = guide.at(level);
            std::cerr << "Decoder level " << level + 1 << ", " << mask.size() << " cells\n";
            // Only the final, narrow feature map needs extra space at 1024.
            // At most 864 MiB of 27-neighbour indices on this level.
            size_t limit = side == 1024 && level == 3 ? 8388608 : 4200000;
            if (mask.empty() || mask.size() > limit)
                throw std::runtime_error("Sparse decoder exceeded cell budget or collapsed");
            vector<Coord> next;
            next.reserve(mask.size());
            for (int k : mask) {
                auto p = g.points.at(k / 8);
                for (int d = 0; d < 3; ++d)
                    p[d] = 2 * p[d] + ((k >> d) & 1);
                next.push_back(p);
            }
            A idx(mask.begin(), {int(mask.size())}, mx::int32);
            auto up = [&](const A &data) { return take(reshape(data, {-1, data.shape(-1) / 8}), idx, 0); };
            auto skip = repeat(up(x), 4, 1);
            auto h = up(conv(silu(ln(x, b + ".norm1")), g, b + ".conv1"));
            eval(h, skip);
            g = Grid(std::move(next));
            x = skip + conv(silu(norm(h)), g, b + ".conv2");
            eval(x);
        }
        auto out = mx::contiguous(fp(linear(norm(x, 1e-5f), "output_layer")));
        eval(out);
        return out;
    }
};

inline Mesh dual_mesh(const vector<Coord> &pts, const A &out, bool y_up, int resolution) {
    auto index = lookup(pts);
    Mesh m;
    if (out.shape() != mx::Shape{int(pts.size()), 7})
        throw std::runtime_error("Invalid dual grid channels");
    auto raw = out.data<float>();
    vector<float> score;
    for (size_t i = 0; i < pts.size(); ++i) {
        Point v;
        for (int d = 0; d < 3; ++d)
            v[d] = (pts[i][d] + 2.f / (1.f + std::exp(-raw[7 * i + d])) - 0.5f) / resolution - 0.5f;
        m.xyz.push_back(y_up ? v : Point{v[0], v[2], -v[1]});
        float a = raw[7 * i + 6];
        score.push_back(std::max(0.f, a) + std::log1p(std::exp(-std::abs(a))));
    }
    for (size_t i = 0; i < pts.size(); ++i)
        for (int d = 0; d < 3; ++d)
            if (raw[i * 7 + 3 + d] > 0) {
                Coord b = pts[i], e = pts[i];
                b[(d + 2) % 3]++;
                e[(d + 1) % 3]++;
                Coord c = b;
                c[(d + 1) % 3]++;
                auto j = index.find(key(b)), k = index.find(key(c)), l = index.find(key(e));
                if (j == index.end() || k == index.end() || l == index.end())
                    continue;
                unsigned a = unsigned(i), u = j->second, v = k->second, w = l->second;
                if (score[a] * score[v] > score[u] * score[w])
                    m.faces.insert(m.faces.end(), {a, u, v, a, v, w});
                else
                    m.faces.insert(m.faces.end(), {a, u, w, w, u, v});
            }
    return m;
}

inline A unscale(const A &x, bool texture) {
    return x * A(texture ? tex_std : shape_std, {32}, mx::float32) +
           A(texture ? tex_mean : shape_mean, {32}, mx::float32);
}
} // namespace shape
