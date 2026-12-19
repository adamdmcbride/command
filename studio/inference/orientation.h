#pragma once
#include "surface.h"
#include <unordered_map>
namespace shape {
inline Point difference(const Point &a, const Point &b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
inline Point cross(const Point &a, const Point &b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
inline float dot(const Point &a, const Point &b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// The dual decoder predicts which edges cross, without an inside/outside
// bit. Propagate winding across manifold edges and orient each closed shell.
inline void orient(Mesh &m) {
    struct Incidence {
        int first = -1, second = -1;
        bool ascending = false;
    };
    std::unordered_map<uint64_t, Incidence> edges;
    auto edge = [&](int i) -> Incidence & {
        unsigned a = m.faces[i], b = m.faces[i % 3 == 2 ? i - 2 : i + 1];
        return edges[(uint64_t(std::min(a, b)) << 32) | std::max(a, b)];
    };
    int size = int(m.faces.size());
    std::vector<int> adjacent(size, -1);
    std::vector<bool> reversed(size);
    for (int i = 0; i < size; ++i) {
        auto &record = edge(i);
        bool up = m.faces[i] < m.faces[i % 3 == 2 ? i - 2 : i + 1];
        if (record.first < 0) {
            record.first = i;
            record.ascending = up;
        } else if (record.second < 0) {
            record.second = i;
            adjacent[i] = record.first / 3;
            adjacent[record.first] = i / 3;
            reversed[i] = reversed[record.first] = (up == record.ascending);
        } else
            adjacent[record.first] = adjacent[record.second] = -1;
    }
    std::vector<int> flip(size / 3, -1);
    for (int root = 0; root < size / 3; ++root) {
        if (flip[root] != -1)
            continue;
        flip[root] = 0;
        std::vector<int> component{root};
        double volume = 0;
        for (size_t j = 0; j < component.size(); ++j) {
            int f = component[j];
            for (int i = 3 * f; i < 3 * f + 3; ++i) {
                int other = adjacent[i];
                if (other < 0 || flip[other] != -1)
                    continue;
                flip[other] = flip[f] ^ reversed[i];
                component.push_back(other);
            }
            auto a = m.xyz[m.faces[3 * f]], b = m.xyz[m.faces[3 * f + 1]], c = m.xyz[m.faces[3 * f + 2]];
            volume += dot(a, cross(b, c)) * (flip[f] ? -1. : 1.);
        }
        for (int f : component)
            if (bool(flip[f]) != (volume < 0))
                std::swap(m.faces[3 * f + 1], m.faces[3 * f + 2]);
    }
}

// Correct a slanted plinth only when a broad plane supports the whole model.
// Candidates are sampled from the underside. Require supporting vertices on
// all four quadrants, with almost all geometry above the proposed plane.
inline void level_base(Mesh &m) {
    const auto &v = m.xyz;
    Point lo = v.front(), hi = lo;
    for (auto &p : v)
        for (int j = 0; j < 3; ++j) {
            lo[j] = std::min(lo[j], p[j]);
            hi[j] = std::max(hi[j], p[j]);
        }
    float span = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]});
    if (!(span > 0))
        return;
    float margin = .012f * span;
    float best = 0;
    Point up{0, 1, 0};
    auto consider = [&](Point n, Point anchor) {
        float length = std::sqrt(dot(n, n));
        if (length < 1e-10f)
            return;
        if (n[1] < 0)
            length = -length;
        for (auto &x : n)
            x /= length;
        if (n[1] < .87f)
            return;
        float d = dot(n, anchor);
        int hits = 0, below = 0, seen = 0;
        unsigned quadrants = 0;
        for (size_t j = 0; j < v.size(); j += std::max<size_t>(v.size() / 2500, 1)) {
            auto p = v[j];
            float h = dot(n, p) - d;
            ++seen;
            if (h < -margin)
                ++below;
            if (std::abs(h) > margin)
                continue;
            ++hits;
            int q = 0;
            for (int k : {0, 2}) {
                float dx = p[k] - .5f * (lo[k] + hi[k]);
                if (std::abs(dx) < .14f * (hi[k] - lo[k])) {
                    q = -1;
                    break;
                }
                q = q * 2 + (dx > 0);
            }
            if (q >= 0)
                quadrants |= 1u << q;
        }
        // A simple plinth can account for under 5% of the vertices once
        // UV seams split the more detailed parts of the mesh.
        if (quadrants != 15 || below * 100 > seen || hits * 25 < seen)
            return;
        float score = float(hits - 4 * below) / seen;
        if (score > best) {
            best = score;
            up = n;
        }
    };
    consider(up, lo);
    auto step = std::max<size_t>(1, m.faces.size() / 2400) * 3;
    for (size_t i = 0; i < m.faces.size(); i += step) {
        auto a = v[m.faces[i]], b = v[m.faces[i + 1]], c = v[m.faces[i + 2]];
        if (a[1] > lo[1] + .42f * (hi[1] - lo[1]))
            continue;
        consider(cross(difference(b, a), difference(c, a)), a);
    }
    if (up[1] > .999f)
        return;
    auto axis = cross(up, {0, 1, 0});
    for (auto &p : m.xyz) {
        auto a = cross(axis, p), b = cross(axis, a);
        for (int j = 0; j < 3; ++j)
            p[j] += a[j] + b[j] / (1 + up[1]);
    }
}
} // namespace shape
