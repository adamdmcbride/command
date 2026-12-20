// SPDX-License-Identifier: MIT
// c++ -std=c++17 -O2 -Wall -Werror stencil_trace.cpp -o stencil_trace
// Pass the complete stderr stream of the observer build on stdin.
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {
using Lines = std::vector<std::string>;

// Independent low-byte oracle. The ninth entry is the draw-wide result
// for operands (123, 13), or (123, 2) for dynamic shifts.
constexpr unsigned results[18][9] = {
    {0, 1, 87, 234, 1, 35, 1, 239, 136},
    {254, 255, 167, 8, 253, 221, 1, 1, 110},
    {90, 91, 31, 178, 91, 123, 91, 183, 210},
    {255, 0, 87, 105, 1, 128, 128, 180, 63},
    {0, 13, 154, 186, 86, 0, 254, 128, 236},
    {255, 252, 172, 152, 52, 128, 127, 1, 30},
    {83, 181, 172, 109, 155, 156, 154, 178, 187},
    {255, 252, 253, 218, 208, 42, 44, 30, 13},
    {255, 252, 172, 152, 52, 128, 255, 255, 30},
    {73, 172, 182, 83, 155, 156, 127, 178, 187},
    {255, 255, 255, 255, 208, 42, 211, 30, 13},
    {32, 32, 32, 35, 95, 94, 94, 94, 118},
    {255, 0, 0, 255, 209, 213, 211, 30, 132},
    {0, 0, 0, 36, 208, 213, 211, 28, 128},
    {0, 3, 83, 103, 203, 127, 0, 0, 225},
    {0, 1, 121, 121, 137, 255, 255, 31, 123},
    {0, 2, 128, 113, 153, 231, 230, 2, 118},
    {0, 0, 172, 86, 69, 127, 63, 0, 30},
};

Lines sequence(bool baseline, int scale) {
    Lines lines;
    for (int row = 0; row <= 120 * scale; ++row) {
        const std::string number = std::to_string(row + 1);
        if (row) lines.emplace_back("V3D_STENCIL_OBS 0 0 55 -1");
        lines.push_back("STENCIL_DRAW " + number);
        const int i = row % 20;
        const bool back = (row / 20) % 2;
        if (row == 120 * scale) {
            lines.emplace_back("V3D_STENCIL_OBS 0 0 90 38");
        } else if ((baseline && row >= 120 * (scale - 1)) || i == 17 || i == 18) {
            // Only the active face runs in the fragment shader on ALWAYS.
            const bool never = i < 16 && !(i % 2);
            const int faces = never ? 0 : back ? 2 : 1;
            lines.push_back("V3D_STENCIL_OBS 0 " + std::to_string(faces) +
                            (back ? " 38 90" : " 90 38"));
        } else {
            const unsigned value = results[row / 40][i < 16 ? i / 2 : 8];
            const std::string ref = std::to_string(value);
            lines.push_back("V3D_STENCIL_OBS " + std::to_string(value + 1) +
                            " 0 " + ref + " " + ref);
        }
        lines.push_back("STENCIL_END " + number);
    }
    return lines;
}

// Only the two known no-device diagnostics are permitted, each at most
// once in its original position. Do not silently ignore other GL errors.
bool verify(std::istream &in, const Lines &expected, bool quiet = false) {
    std::string line;
    size_t index = 0;
    int errors = 0;
    bool param = false, exported = false;
    while (std::getline(in, line)) {
        if (!index && !param && line == "MESA: error: Unknown DRM_IOCTL_V3D_GET_PARAM 4096") {
            param = true;
            continue;
        }
        if (index == expected.size() && !exported && line == "MESA: error: Export failed") {
            exported = true;
            continue;
        }
        if (index >= expected.size()) return false;
        if (line != expected[index]) {
            if (!quiet && errors < 4)
                std::cerr << "TRACE_WRONG token=" << index + 1 << " got=" << line
                          << " want=" << expected[index] << '\n';
            ++errors;
        }
        ++index;
    }
    if (!quiet)
        std::cout << "OFFSET_TRACE tokens=" << index << " mismatches=" << errors
                  << " shim_param=" << param << " shim_export=" << exported << '\n';
    return in.eof() && !in.bad() && index == expected.size() && errors == 0;
}

bool self_test(int scale) {
    int refused = 0;
    for (bool baseline : {false, true}) {
        const Lines expected = sequence(baseline, scale);
        auto match = [&](const Lines &lines) {
            std::ostringstream text;
            for (const auto &line : lines) text << line << '\n';
            std::istringstream stream(text.str());
            return verify(stream, expected, true);
        };
        if (expected.size() != 480u * scale + 3u || !match(expected) ||
            match(sequence(!baseline, scale)))
            return false;
        ++refused;
        Lines shim = expected;
        shim.insert(shim.begin(), "MESA: error: Unknown DRM_IOCTL_V3D_GET_PARAM 4096");
        shim.emplace_back("MESA: error: Export failed");
        if (!match(shim)) return false;
        for (size_t i = 0; i < expected.size(); ++i) {
            Lines changed = expected;
            changed.erase(changed.begin() + i);
            if (match(changed)) return false;
            changed.insert(changed.begin() + i, 2, expected[i]);
            if (match(changed)) return false;
            changed = expected;
            changed[i].back() = 'X';
            if (match(changed)) return false;
            refused += 3;
        }
    }
    std::cout << "OFFSET_SELFTEST refused=" << refused << '\n';
    return refused == 2880 * scale + 20;
}
}

int main(int argc, char **argv) {
    const std::string mode = argc > 1 ? argv[1] : "";
    const int scale = mode == "--absolute" ? 6 :
                      mode == "--complement" ? 5 : mode == "--unsigned" ? 4 :
                      mode == "--select" ? 3 :
                      mode == "--math" ? 2 : 1;
    if (scale > 1) { --argc; ++argv; }
    bool baseline = false, expected = false;
    if (argc == 2 && std::string(argv[1]) == "--self-test") return self_test(scale) ? 0 : 1;
    for (int i = 1; i < argc; ++i) {
        const std::string arg(argv[i]);
        if (arg == "--baseline" && !baseline) baseline = true;
        else if (arg == "--expected" && !expected) expected = true;
        else return 2;
    }
    const Lines lines = sequence(baseline, scale);
    if (expected) {
        for (const auto &line : lines) std::cout << line << '\n';
        return 0;
    }
    if (!verify(std::cin, lines)) return 1;
    std::cout << "OFFSET_PASS rows=" << (120 * scale + 1) << " clears=" << (120 * scale)
              << " fixed=" << (108 * (scale - int(baseline)))
              << " varying_controls=" << (12 * scale) << " ordinary=1\n";
}
