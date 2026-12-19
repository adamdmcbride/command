#include "pixal.h"
#include "orientation.h"
#include "views.h"
#include <iostream>
using namespace shape;
void check(bool ok, const char *why) {
    if (!ok)
        throw std::runtime_error(why);
}
int main() try {
    auto x = noise({32768}, 345);
    float variance = var(x).item<float>();
    check(variance > .90f && variance < 1.10f, "flow requires unit variance");
    check(all(x == noise({32768}, 345)).item<bool>(), "seed replay");
    check(any(x != noise({32768}, 346)).item<bool>(), "different seeds");
    check(key({1023, 0, 1024}) != key({1023, 1, 0}), "high grid coordinate collision");
    auto h = rotation();
    check(all(matmul(h, h) == mx::eye(256)).item<bool>(), "ConvRot inverse");
    vector<float> empty(125, -1.f);
    check(surface(empty, 4).faces.empty(), "no geometry from empty field");
    empty[62] = 1.f;
    auto m = surface(empty, 4);
    check(m.xyz.size() == 8 && m.faces.size() == 36, "one occupied point");
    for (int i = 0; i < 36; i += 3) {
        auto a = m.xyz[m.faces[i]], b = m.xyz[m.faces[i + 1]], c = m.xyz[m.faces[i + 2]];
        float volume = 0;
        for (int d = 0; d < 3; ++d)
            volume += a[d] * (b[(d + 1) % 3] * c[(d + 2) % 3] - b[(d + 2) % 3] * c[(d + 1) % 3]);
        check(volume > 0, "surface winding");
    }
    std::swap(m.faces[1], m.faces[2]);
    orient(m);
    for (size_t i = 0; i < m.faces.size(); i += 3) {
        auto a = m.xyz[m.faces[i]], b = m.xyz[m.faces[i + 1]], c = m.xyz[m.faces[i + 2]];
        check(dot(a, cross(b, c)) > 0, "dual mesh orientation");
    }
    for (auto &p : m.xyz) {
        float y = p[1], z = p[2];
        p[1] = .96f * y - .28f * z;
        p[2] = .28f * y + .96f * z;
    }
    // Dense detail above a simple base must not overwhelm its support.
    auto detailed = m;
    detailed.xyz.insert(detailed.xyz.end(), 80, Point{0, .01f, 0});
    level_base(detailed);
    for (size_t i = 0; i < m.xyz.size(); ++i)
        check(std::abs(std::abs(detailed.xyz[i][1]) - (1.01f / 12.f)) < .0001f, "sparse support");
    level_base(m);
    for (auto &p : m.xyz)
        check(std::abs(std::abs(p[1]) - (1.01f / 12.f)) < .0001f, "level support");
    Schedule path(15);
    auto z = noise({1, 8, 8, 4}, 123);
    for (int i = 0; i < 15; ++i)
        z = path.step(z, zeros_like(z), i);
    check(all(isfinite(z)).item<bool>(), "paint schedule");
    std::cout << "Native sampler, rotation, surface and paint checks passed\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << "\n";
    return 1;
}
