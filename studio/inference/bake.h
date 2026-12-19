#pragma once
#include "../xatlas/xatlas.h"
#include "sparse.h"
#include <memory>

namespace shape {
void texture(Mesh &, int, int, const vector<unsigned char> &);

template <class Color> void atlas_bake(Mesh &m, Color sample) {
    constexpr bool pbr = std::tuple_size_v<decltype(sample(Point{}))> == 5;
    std::unique_ptr<xatlas::Atlas, decltype(&xatlas::Destroy)> atlas(xatlas::Create(), xatlas::Destroy);
    xatlas::MeshDecl decl;
    decl.vertexCount = m.xyz.size();
    decl.vertexPositionData = m.xyz.data();
    decl.vertexPositionStride = sizeof(Point);
    decl.indexCount = m.faces.size();
    decl.indexData = m.faces.data();
    decl.indexFormat = xatlas::IndexFormat::UInt32;
    if (xatlas::AddMesh(atlas.get(), decl) != xatlas::AddMeshError::Success)
        throw std::runtime_error("UV chart input rejected");
    xatlas::PackOptions options;
    options.resolution = 1024;
    options.padding = 4;
    xatlas::Generate(atlas.get(), {}, options);
    int width = atlas->width, height = atlas->height;
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096 || atlas->meshCount != 1 ||
        atlas->atlasCount > 1)
        throw std::runtime_error("Invalid UV atlas extent");
    auto &charts = atlas->meshes[0];
    Mesh result;
    result.faces.assign(charts.indexArray, charts.indexArray + charts.indexCount);
    for (unsigned i = 0; i < charts.vertexCount; ++i) {
        auto &v = charts.vertexArray[i];
        result.xyz.push_back(m.xyz.at(v.xref));
        result.uv.push_back({v.uv[0] / width, v.uv[1] / height});
    }
    vector<unsigned char> rgb(3 * width * height), painted(width * height);
    vector<unsigned char> material(pbr ? rgb.size() : 0);
    vector<int> queue;
    for (unsigned i = 0; i < charts.indexCount; i += 3) {
        auto a = result.faces[i], b = result.faces[i + 1], c = result.faces[i + 2];
        auto p = charts.vertexArray[a].uv, q = charts.vertexArray[b].uv, r = charts.vertexArray[c].uv;
        float det = (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0]);
        if (std::abs(det) < 1e-7f)
            continue;
        int x0 = std::max(0, int(std::min({p[0], q[0], r[0]}))),
            x1 = std::min(width - 1, int(std::max({p[0], q[0], r[0]})));
        int y0 = std::max(0, int(std::min({p[1], q[1], r[1]}))),
            y1 = std::min(height - 1, int(std::max({p[1], q[1], r[1]})));
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                float dx = x + .5f - p[0], dy = y + .5f - p[1];
                float u = (dx * (r[1] - p[1]) - dy * (r[0] - p[0])) / det,
                      v = (dy * (q[0] - p[0]) - dx * (q[1] - p[1])) / det;
                if (u < 0 || v < 0 || u + v > 1)
                    continue;
                Point pos;
                for (int j = 0; j < 3; ++j)
                    pos[j] = (1 - u - v) * result.xyz[a][j] + u * result.xyz[b][j] + v * result.xyz[c][j];
                auto tint = sample(pos);
                if (tint[0] < 0)
                    continue;
                int k = x + y * width;
                for (int j = 0; j < 3; ++j)
                    rgb[k * 3 + j] =
                        static_cast<unsigned char>(std::clamp(tint[j] * 255.f + .5f, 0.f, 255.f));
                if constexpr (pbr) {
                    // The decoder emits metallic then roughness. glTF uses G for roughness and B for
                    // metallic.
                    material[k * 3 + 1] =
                        static_cast<unsigned char>(std::clamp(tint[4] * 255.f + .5f, 0.f, 255.f));
                    material[k * 3 + 2] =
                        static_cast<unsigned char>(std::clamp(tint[3] * 255.f + .5f, 0.f, 255.f));
                }
                painted[k] = 1;
                queue.push_back(k);
            }
    }
    if (queue.empty())
        throw std::runtime_error("UV bake produced no valid texels");
    for (size_t i = 0; i < queue.size(); ++i) {
        int k = queue[i];
        for (int j : {k - width, k + width, k - 1, k + 1}) {
            if (j < 0 || j >= width * height || painted[j] || std::abs(k % width - j % width) > 1)
                continue;
            std::copy_n(rgb.data() + 3 * k, 3, rgb.data() + 3 * j);
            if constexpr (pbr)
                std::copy_n(material.data() + 3 * k, 3, material.data() + 3 * j);
            painted[j] = 1;
            queue.push_back(j);
        }
    }
    texture(result, width, height, rgb);
    if constexpr (pbr)
        texture(result, width, height, material);
    m = std::move(result);
}
// Texels in the decoded sparse grid follow the same subdivision as the
// shape. Unwrap the simplified mesh, sample the original high-detail cells
// and extend chart boundaries into their gutters before filtering.
inline void bake(Mesh &m, const vector<Coord> &cells, const A &color, bool y_up, int resolution) {
    if (color.shape() != mx::Shape{int(cells.size()), 6})
        throw std::runtime_error("Invalid texture channels");
    auto index = lookup(cells);
    const float *raw = color.data<float>();
    auto lookup_color = [&](Point p, int radius) {
        if (!y_up)
            p = {p[0], -p[2], p[1]};
        Coord center;
        for (int i = 0; i < 3; ++i) {
            p[i] = (p[i] + .5f) * resolution - .5f;
            center[i] = int(std::round(p[i]));
        }
        std::array<float, 5> out{};
        float mass = 0;
        for (int r = 0; r <= radius; ++r) {
            for (int u = -r; u <= r; ++u)
                for (int v = -r; v <= r; ++v)
                    for (int w = -r; w <= r; ++w) {
                        if (std::max({std::abs(u), std::abs(v), std::abs(w)}) != r)
                            continue;
                        Coord coord = {center[0] + u, center[1] + v, center[2] + w};
                        auto hit = index.find(key(coord));
                        if (hit == index.end())
                            continue;
                        float distance = .1f;
                        for (int j = 0; j < 3; ++j)
                            distance += (coord[j] - p[j]) * (coord[j] - p[j]);
                        float weight = 1.f / (distance * distance);
                        for (int j = 0; j < 5; ++j)
                            out[j] += weight * std::clamp(.5f + .5f * raw[6 * hit->second + j], 0.f, 1.f);
                        mass += weight;
                    }
            if (mass > 0)
                break;
        }
        if (mass > 0)
            for (auto &c : out)
                c /= mass;
        else
            out.fill(-1.f);
        return out;
    };
    atlas_bake(m, [&](Point p) { return lookup_color(p, 3); });
}
} // namespace shape
