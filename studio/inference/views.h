#pragma once
#include "bake.h"
#include "paint.h"

namespace shape {
struct Views {
    int side;
    Point center{};
    float scale;
    struct Layer {
        vector<float> depth;
        vector<float> normal, position;
    };
    std::array<Layer, 6> maps;
    Point local(Point p) const {
        for (int i = 0; i < 3; ++i)
            p[i] = (p[i] - center[i]) * scale;
        return {-p[0], p[2], -p[1]};
    }
    Point pixel(Point p, int view) const {
        auto [x, y, z] = p;
        Point views[] = {{-x, z, y}, {-y, z, -x}, {x, z, -y}, {y, z, x}, {-x, y, -z}, {x, y, z}};
        auto q = views[view];
        for (int j = 0; j < 2; ++j)
            q[j] = (q[j] / 1.2f + .5f) * (side - 1);
        return q;
    }
    static Point unit(Point u) {
        float r = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
        if (r > 1e-10f)
            for (auto &x : u)
                x /= r;
        return u;
    }
    explicit Views(const Mesh &m, int size) : side(size) {
        Point lo = m.xyz.front(), hi = lo;
        for (auto &p : m.xyz)
            for (int j = 0; j < 3; ++j) {
                lo[j] = std::min(lo[j], p[j]);
                hi[j] = std::max(hi[j], p[j]);
            }
        for (int j = 0; j < 3; ++j)
            center[j] = (lo[j] + hi[j]) * .5f;
        float r2 = 0.f;
        for (auto &p : m.xyz) {
            float d = 0.f;
            for (int j = 0; j < 3; ++j)
                d += (p[j] - center[j]) * (p[j] - center[j]);
            r2 = std::max(r2, d);
        }
        if (!(r2 > 0))
            throw std::runtime_error("Degenerate model");
        scale = .575f / std::sqrt(r2);
        vector<Point> v, normals(m.xyz.size());
        for (auto &p : m.xyz)
            v.push_back(local(p));
        for (size_t i = 0; i < m.faces.size(); i += 3) {
            auto a = m.faces[i], b = m.faces[i + 1], c = m.faces[i + 2];
            Point u, t;
            for (int j = 0; j < 3; ++j) {
                u[j] = v[b][j] - v[a][j];
                t[j] = v[c][j] - v[a][j];
            }
            // Mapping from Y-up into control-map space reverses handedness.
            auto n = unit({u[2] * t[1] - u[1] * t[2], u[0] * t[2] - u[2] * t[0], u[1] * t[0] - u[0] * t[1]});
            for (auto k : {a, b, c})
                for (int j = 0; j < 3; ++j)
                    normals[k][j] += n[j];
        }
        for (auto &n : normals)
            n = unit(n);
        for (int view = 0; view < 6; ++view) {
            auto &map = maps[view];
            map.depth.assign(side * side, -1.f);
            map.normal.assign(side * side * 3, 1.f);
            map.position = map.normal;
            for (size_t i = 0; i < m.faces.size(); i += 3) {
                auto a = m.faces[i], b = m.faces[i + 1], c = m.faces[i + 2];
                auto p = pixel(v[a], view), q = pixel(v[b], view), r = pixel(v[c], view);
                float det = (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0]);
                if (std::abs(det) < 1e-7f)
                    continue;
                int x0 = int(std::min({p[0], q[0], r[0]})), x1 = int(std::max({p[0], q[0], r[0]}));
                int y0 = int(std::min({p[1], q[1], r[1]})), y1 = int(std::max({p[1], q[1], r[1]}));
                for (int y = y0; y <= y1; ++y)
                    for (int x = x0; x <= x1; ++x) {
                        float dx = x - p[0], dy = y - p[1];
                        float u = (dx * (r[1] - p[1]) - dy * (r[0] - p[0])) / det,
                              w = (dy * (q[0] - p[0]) - dx * (q[1] - p[1])) / det;
                        if (u < 0 || w < 0 || u + w > 1)
                            continue;
                        int k = x + y * side;
                        float depth = (1 - u - w) * p[2] + u * q[2] + w * r[2];
                        if (depth <= map.depth[k])
                            continue;
                        map.depth[k] = depth;
                        for (int j = 0; j < 3; ++j) {
                            float n = (1 - u - w) * normals[a][j] + u * normals[b][j] + w * normals[c][j];
                            float pos = (1 - u - w) * v[a][j] + u * v[b][j] + w * v[c][j];
                            map.normal[k * 3 + j] = .5f + .5f * n;
                            map.position[k * 3 + j] = .5f - pos / 1.15f;
                        }
                    }
            }
        }
    }
    Point sample(const vector<A> &views, Point p) const {
        float weights[] = {1.f, .2f, .55f, .2f, .16f, .1f};
        Point tint{};
        float total = 0;
        for (int view = 0; view < 6; ++view) {
            auto pos = pixel(local(p), view);
            int x = int(pos[0] + .5f), y = int(pos[1] + .5f), k = y * side + x;
            auto &map = maps[view];
            if (std::abs(map.depth[k] - pos[2]) > 2.f / side)
                continue;
            Point n;
            for (int j = 0; j < 3; ++j)
                n[j] = 2 * map.normal[k * 3 + j] - 1;
            float dot = pixel(n, view)[2];
            if (dot < .18f)
                continue;
            float score = weights[view] * dot * dot * dot * dot;
            total += score;
            for (int j = 0; j < 3; ++j)
                tint[j] += score * views[view].data<float>()[k * 3 + j];
        }
        if (total == 0)
            return {-1, -1, -1};
        for (auto &c : tint)
            c /= total;
        return tint;
    }
};

// UniPC, order two, v prediction, trailing schedule, zero terminal SNR.
struct Schedule {
    vector<int> timesteps;
    vector<double> alpha, sigma, lambda;
    std::optional<A> sample, latest, older;
    explicit Schedule(int steps) {
        double cum = 1;
        vector<double> curve;
        for (int i = 0; i < 1000; ++i) {
            double root = std::sqrt(.00085) + (std::sqrt(.012) - std::sqrt(.00085)) * i / 999.;
            cum *= 1 - root * root;
            curve.push_back(std::sqrt(cum));
        }
        for (int i = 0; i < steps; ++i) {
            int t = int(std::round(1000. - 1000. * i / steps)) - 1;
            timesteps.push_back(t);
            double a =
                t == 999 ? 1. / 4096. : (curve[t] - curve.back()) * curve[0] / (curve[0] - curve.back());
            alpha.push_back(a);
            sigma.push_back(std::sqrt(1. - a * a));
            lambda.push_back(std::log(a / sigma.back()));
        }
    }
    A step(A x, const A &v, int i) {
        A clean = x * float(alpha[i]) - v * float(sigma[i]);
        if (i + 1 == int(alpha.size()))
            return clean;
        if (i > 0) {
            double h = lambda[i - 1] - lambda[i], phi = std::expm1(h);
            auto correction = (clean - *latest) * .5f;
            if (i > 1) {
                double r = (lambda[i - 1] - lambda[i - 2]) / h;
                double a = phi / h - 1., b1 = a / phi, b2 = 2. * (a / h - .5) / phi;
                double rho = (b1 - b2) / (1. - r);
                correction = (*older - *latest) * float(rho / r) + (clean - *latest) * float(b1 - rho);
            }
            x = *sample * float(sigma[i] / sigma[i - 1]) - (*latest + correction) * float(alpha[i] * phi);
        }
        auto pred = clean;
        double h = lambda[i] - lambda[i + 1];
        if (i > 0)
            pred = pred + (*latest - clean) * float(.5 * h / (lambda[i - 1] - lambda[i]));
        sample = x;
        older = latest;
        latest = clean;
        return x * float(sigma[i + 1] / sigma[i]) - pred * float(alpha[i + 1] * std::expm1(h));
    }
};

inline void paint_model(Mesh &mesh, const A &reference, const string &path, uint64_t seed, int steps) {
    int side = reference.shape(1);
    Views views(mesh, side);
    auto vw = paint_weights(path, "vae");
    Paint vae{{vw, ""}};
    vector<A> n, p;
    for (auto &map : views.maps) {
        n.push_back(vae.encode(A(map.normal.begin(), {1, side, side, 3}, mx::float32)));
        p.push_back(vae.encode(A(map.position.begin(), {1, side, side, 3}, mx::float32)));
    }
    auto controls = concatenate({concatenate(n, 0), concatenate(p, 0)}, 3);
    auto ref = vae.encode(reference);
    auto weights = paint_weights(path, "unet");
    Paint dual{{weights, "unet_dual."}}, main{{weights, "unet."}};
    Weights context;
    auto base = main.get("learned_text_clip_gen");
    eval(dual.denoise(ref, 0, main.get("learned_text_clip_ref"), context, true));
    auto x = shape::noise({6, side / 8, side / 8, 4}, seed);
    Schedule schedule(steps);
    for (int i = 0; i < steps; ++i) {
        auto input = concatenate({x, controls}, 3);
        auto a = main.denoise(input, schedule.timesteps[i], base, context, true);
        auto b = main.denoise(input, schedule.timesteps[i], zeros_like(base), context, false);
        x = schedule.step(x, 2.f * a - b, i);
        eval(x);
        std::cerr << "Paint " << i + 1 << "/" << steps << "\n";
    }
    vector<A> colors;
    for (auto &one : split(x, 6, 0)) {
        auto img = vae.decode(one);
        eval(img);
        if (img.shape() != mx::Shape{1, side, side, 3} || !all(isfinite(img)).item<bool>())
            throw std::runtime_error("Nonfinite paint");
        colors.push_back(img);
    }
    atlas_bake(mesh, [&](Point p) { return views.sample(colors, p); });
}
} // namespace shape
