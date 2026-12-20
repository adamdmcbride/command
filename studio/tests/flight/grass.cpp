#include "../../graphics/world/native/grass_tiles.h"
#include <cassert>
#include <cmath>

int main() {
    constexpr float old[] = {1, .6f, .35f, .18f, .08f, .04f};
    constexpr int joints[] = {3, 3, 2, 2, 1, 1};
    int saved = 0;
    auto check = [&](float keep) {
        int was = 0;
        while (was < 5 && keep <= old[was + 1])
            ++was;
        auto tile = command::grass_tiles::levels[command::grass_tiles::select(keep)];
        int count = int(46 * 46 * tile.share);
        int prior = int(46 * 46 * old[was]);
        assert(tile.joints == joints[was] && count <= prior);
        // Ranks are sorted. The first omitted blade and every later one
        // must already have zero width, even at the nearest point.
        if (count < prior) {
            assert(float(count) / (46 * 46) >= keep);
            saved += prior - count;
        }
    };
    for (int i = 0; i <= 100000; ++i)
        check(float(i) / 100000);
    for (float boundary : old) {
        check(boundary);
        check(std::nextafter(boundary, 0.f));
        check(std::nextafter(boundary, 1.f));
    }
    assert(saved > 0);
}
