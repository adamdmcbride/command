#pragma once
#include <meshoptimizer.h>
#include <array>
#include <vector>
#include <fstream>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <cstdint>

namespace shape {
using Point = std::array<float, 3>;
struct Mesh {
    std::vector<Point> xyz;
    std::vector<unsigned> faces;
    void reduce(size_t target) {
        if (faces.empty())
            throw std::runtime_error("No surface in generated field");
        if (faces.size() > target * 3) {
            auto count = meshopt_simplify(faces.data(), faces.data(), faces.size(), xyz[0].data(), xyz.size(),
                                          sizeof(Point), target * 3, 0.04f);
            if (count == 0)
                throw std::runtime_error("Empty simplified mesh");
            faces.resize(count);
            if (count > target * 4) {
                // Dual grids can have many open boundaries, which prevent
                // edge collapse. Cluster on the requested budget before UVs.
                std::vector<unsigned> compact(faces.size());
                size_t used =
                    meshopt_simplifySloppy(compact.data(), faces.data(), faces.size(), xyz[0].data(),
                                           xyz.size(), sizeof(Point), nullptr, target * 3, 1.f, nullptr);
                if (!used || used > target * 4)
                    throw std::runtime_error("Could not fit generated surface to face budget");
                compact.resize(used);
                faces = std::move(compact);
            }
        }
        xyz.resize(meshopt_optimizeVertexFetch(xyz.data(), faces.data(), faces.size(), xyz.data(), xyz.size(),
                                               sizeof(Point)));
    }
    std::vector<std::array<float, 2>> uv;
    std::vector<unsigned char> png;
    void write(const char *path) const {
        std::ofstream stream(path, std::ios::binary);
        stream.exceptions(std::ios::badbit | std::ios::failbit);
        uint32_t counts[] = {uint32_t(xyz.size()), uint32_t(faces.size())};
        stream.write(reinterpret_cast<const char *>(counts), sizeof(counts));
        stream.write(reinterpret_cast<const char *>(xyz.data()), xyz.size() * sizeof(Point));
        stream.write(reinterpret_cast<const char *>(faces.data()), faces.size() * sizeof(unsigned));
        stream.write(reinterpret_cast<const char *>(uv.data()), uv.size() * 8);
        stream.write(reinterpret_cast<const char *>(png.data()), png.size());
        stream.close();
    }
};

// Surface nets. Average the edge roots for each active cell. The four cells
// around each sign-changing edge form a quad whose winding faces outward.
inline Mesh surface(const std::vector<float> &s, int res) {
    int n = res + 1;
    const int step[] = {n * n, n, 1};
    std::vector<int> cell(s.size(), -1);
    Mesh m;
    for (int x = 0; x < res; ++x)
        for (int y = 0; y < res; ++y)
            for (int z = 0; z < res; ++z) {
                int at = (x * n + y) * n + z;
                int loc[] = {x, y, z};
                bool inside = s[at] > 0;
                int edges = 0;
                Point mean{};
                for (int axis = 0; axis < 3; ++axis) {
                    int u = (axis + 1) % 3, v = (axis + 2) % 3;
                    for (int i = 0; i < 2; ++i)
                        for (int j = 0; j < 2; ++j) {
                            int k = at + i * step[u] + j * step[v];
                            float a = s[k], b = s[k + step[axis]];
                            if ((a > 0) == (b > 0))
                                continue;
                            mean[axis] += a / (a - b);
                            mean[u] += i;
                            mean[v] += j;
                            ++edges;
                        }
                }
                if (!edges)
                    continue;
                for (int d = 0; d < 3; ++d)
                    mean[d] = 1.01f * (2.f * (loc[d] + mean[d] / edges) / res - 1.f);
                cell[at] = int(m.xyz.size());
                m.xyz.push_back(mean);
                for (int d = 0; d < 3; ++d) {
                    if ((s[at + step[d]] > 0) == inside)
                        continue;
                    int u = (d + 1) % 3, v = (d + 2) % 3;
                    if (!loc[u] || !loc[v])
                        continue;
                    if (!inside)
                        std::swap(u, v);
                    int a = at - step[u], b = a - step[v], c = at - step[v];
                    for (int k : {at, a, b, at, b, c}) {
                        if (cell[k] < 0)
                            throw std::runtime_error("Missing surface neighbour");
                        m.faces.push_back(unsigned(cell[k]));
                    }
                }
            }
    return m;
}
} // namespace shape
