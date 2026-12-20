// SPDX-License-Identifier: MIT
// c++ -std=c++17 -O2 stencil_trace.cpp -o stencil_trace
// ./stencil_trace < stimulus.stderr    or    ./stencil_trace --expected
#include <array>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {
struct Row { int encoded, faces, front, back; };
std::vector<Row> sequence() {
    std::vector<Row> rows;
    const std::array<int, 5> truncated = {16, 55, 128, 44, 251};
    // Original 480 rows. The selected op is REPLACE at index 2.
    // GL_NEVER remains entirely in hardware, all other tests use both
    // faces of the software test when no fixed reference is selected.
    for (int k = 0; k < 480; ++k) {
        const int func = k / 30 % 8, s = k / 10 % 3, r = k / 2 % 5, mask = k % 2;
        const bool fixed = k >= 240 && (func + s + r + mask) % 8 == 2;
        const int ref = fixed ? truncated[r] : 90;
        rows.push_back({fixed ? ref + 1 : 0, fixed || !func ? 0 : 3, ref, -1});
    }
    auto uniform = [&](int r) { rows.push_back({r + 1, 0, r, r}); };
    for (int back : {0, 1}) {
        for (int r : truncated) {
            uniform(r); // NEVER / REPLACE
            uniform(r); // EQUAL / INVERT
        }
        uniform(123);
        const Row varying = back ? Row{0, 2, 38, 90} : Row{0, 1, 90, 38};
        rows.push_back(varying); // flat tri
        rows.push_back(varying); // gl_PrimitiveID
        uniform(123);
        for (int r : truncated) uniform(r);
    }
    rows.push_back({0, 0, 90, 38}); // plain shader restores the API state
    return rows;
}
}

int main(int argc, char **argv) {
    const auto rows = sequence();
    if (argc == 2 && std::string(argv[1]) == "--expected") {
        for (const auto &r : rows)
            std::cout << "V3D_STENCIL_OBS " << r.encoded << ' ' << r.faces
                      << ' ' << r.front << ' ' << r.back << '\n';
        return 0;
    }
    if (argc != 1) return 2;
    size_t i = 0;
    int mismatches = 0, fixed = 0, front = -1, back = -1, retained = 0;
    std::string line;
    bool draw = false, observed = false;
    unsigned clears = 0;
    while (std::getline(std::cin, line)) {
        if (line.rfind("STENCIL_DRAW ", 0) == 0) {
            if (clears != i || draw || line != "STENCIL_DRAW " + std::to_string(i+1)) return 3;
            draw = true;
            observed = false;
            continue;
        }
        if (line.rfind("STENCIL_END ", 0) == 0) {
            if (!draw || !observed || line != "STENCIL_END " + std::to_string(i)) return 4;
            draw = false;
            continue;
        }
        if (line.find("V3D_STENCIL_OBS") == std::string::npos) continue;
        std::istringstream input(line);
        std::string tag, extra;
        Row got{};
        if (i == rows.size() ||
            !(input >> tag >> got.encoded >> got.faces >> got.front >> got.back) ||
            tag != "V3D_STENCIL_OBS" || (input >> extra)) {
            std::cerr << "TRACE_REFUSED row=" << i+1 << " format or surplus\n";
            return 2;
        }
        if (!draw) {
            // Gallium may draw a quad to clear the stencil between trials.
            if (i == 0 || i >= rows.size() || got.encoded || got.faces || got.back != -1) return 5;
            const int expected = i >= 480 ? 55 : std::array<int,3>{16,55,128}[(i/10)%3];
            if (got.front != expected) return 6;
            ++clears;
            front = got.front;
            back = got.back;
            continue;
        }
        if (observed) return 7;
        observed = true;
        const Row &want = rows[i++];
        if (got.front == -1 && got.back == -1) {
            ++retained; // no new packet, both configured values must still agree
        } else {
            front = got.front;
            back = got.back;
        }
        fixed += got.encoded != 0;
        if (got.encoded != want.encoded || got.faces != want.faces ||
            front != want.front || back != want.back) {
            if (++mismatches <= 4)
                std::cerr << "TRACE_WRONG row=" << i << " got=" << got.encoded << ','
                          << got.faces << ',' << front << ',' << back
                          << " want=" << want.encoded << ',' << want.faces << ','
                          << want.front << ',' << want.back << '\n';
        }
    }
    std::cout << "STENCIL_TRACE rows=" << i << " fixed=" << fixed
              << " clears=" << clears << " retained=" << retained << " mismatches=" << mismatches << '\n';
    return std::cin.bad() || draw || mismatches || clears != 518 || i != 519 || fixed != 64 ? 1 : 0;
}
