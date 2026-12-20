// SPDX-License-Identifier: MIT
// Independent acceptance check for the saved, repeated ARM64 probe output.
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {
std::string read(const std::string &dir, const std::string &name) {
    std::ifstream in(dir + "/" + name, std::ios::binary);
    std::ostringstream body;
    if (!in || !(body << in.rdbuf()) || in.bad()) throw name;
    return body.str();
}
struct Counts {
    unsigned stale, missed, surplus;
};
std::string row(const Counts &counts) {
    return " stale=" + std::to_string(counts.stale) +
           " missed=" + std::to_string(counts.missed) +
           " surplus=" + std::to_string(counts.surplus) + "\n";
}
void pair(const std::string &dir, const std::string &name, Counts planes, Counts all) {
    constexpr unsigned draws = 6 + 64*6 + 6 + 6 + 128*(2+6) + 3 + 2;
    const auto expected = "PLANES" + row(planes) +
                          "SHADOW checks=" + std::to_string(draws) + row(all);
    for (auto ext : {".1", ".2"})
        if (read(dir, name+ext) != expected) throw name+ext;
}
}

int main(int argc, char **argv) try {
    if (argc != 2) return 2;
    const std::string dir = argv[1];
    // First three planes and one alias. Each alias-only update has two
    // affected views, each read twice. After the mid-copy update, BOTH
    // subsequent reads are stale, although only the first needs a new copy.
    constexpr Counts initial{4,4,0};
    constexpr Counts original{4 + 128*2*2 + 2, 4 + 128*2 + 1, 0};
    pair(dir, "prior", initial, original);
    pair(dir, "reverted", initial, original);
    // One unrelated imported image, then three unrelated views per update.
    pair(dir, "coarse", {0,0,1}, {0,0,1+128*3});
    pair(dir, "fixed", {0,0,0}, {0,0,0});
    for (auto suffix : {".sha", "-test.sha"}) {
        const auto a = read(dir,std::string("prior")+suffix);
        if (a != read(dir,std::string("reverted")+suffix) ||
            a == read(dir,std::string("fixed")+suffix)) throw std::string(suffix);
    }
    std::cout << "SHADOW_REPLAY_PASS runs=8 checks_each=1431 stale="
              << original.stale << " missed=" << original.missed << " fixed=0\n";
} catch (const std::string &name) {
    std::cerr << "SHADOW_REPLAY_FAIL " << name << '\n';
    return 1;
}
