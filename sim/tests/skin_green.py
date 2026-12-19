"""Exercise the actual write_skin header without linking Godot or the simulation."""
from pathlib import Path
import os
import subprocess
import tempfile

source = (Path(__file__).resolve().parents[1] / "godot/barsim_native_rigs.cpp").read_text()
start = source.index("std::copy(rig.look", source.index("void BarSimNative::write_skin("))
end = source.index("for (const RigPiece&", start)
fixture = r"""
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
struct Rig {
    float look[4], travel, turned, track_half, extent;
    int fired;
};
static void encode(const Rig& rig, float* texel) {
    struct { bool tracks; } rig_anim_{true};
    HEADER
}
int main() {
    int repaired = 0, unchanged = 0;
    float texel[4];
    for (int n = 0; n < 65536; ++n) {
        // Alternate forwards, reverse and opposite turns on the same output.
        for (int mode = 0; mode < 4; ++mode) {
            const float move = float(n - (mode % 2 ? 65536 : 0)) / 16;
            for (float g : {-1.f, 0.f, .125f, .5f, .97f, .999f, .9991f,
                            .9999f, std::nextafter(1.f, 0.f), 1.f, 2.f}) {
                Rig rig{{1.f, g, .25f, .5f}, mode < 2 ? move : 0.f,
                        mode < 2 ? 0.f : move, 1.f, 1.f, 4094};
                encode(rig, texel);
                const float old = n + std::clamp(g, 0.f, 1.f) * .999f;
                const bool carry = old >= n + 1.f;
                const float expected = carry ? std::nextafter(n + 1.f, 0.f) : old;
                const float green = (texel[1] - std::floor(texel[1])) / .999f;
                const int left = mode < 2 ? n : (65536 - n) % 65536;
                if (std::memcmp(&expected, &texel[1], sizeof(float)) ||
                    std::floor(texel[1]) != n || std::abs(green - std::clamp(g, 0.f, 1.f)) > .003f ||
                    texel[0] != 4095.f + .999f || texel[2] != .25f || texel[3] != left + .45f) {
                    std::fprintf(stderr, "steps=%d mode=%d g=%.9g packed=%.9g expected=%.9g\n",
                                 n, mode, g, texel[1], expected);
                    return 1;
                }
                ++(carry ? repaired : unchanged);
            }
        }
    }
    // Fractional reverse travel and turns near a wrap must floor BEFORE adding 65536.
    // Each tiny motion is exactly 1/1024 of a step in one direction or the other.
    const float tiny = 1.f / 16384.f;
    for (float move : {0.f, tiny, -tiny, -1.f, -1.f - tiny, 2048.f, -2048.f}) {
        for (float turn : {0.f, tiny, -tiny, 1.125f, -1.125f}) {
            for (float g : {.5f, .999f, 1.f}) {
                Rig rig{{1.f, g, .25f, .5f}, move, turn, 1.f, 1.f, 4094};
                encode(rig, texel);
                const auto steps = [](float v) { return int(std::floor(v * 16.0)) & 65535; };
                const int left = steps(move - turn), right = steps(move + turn);
                if (std::floor(texel[1]) != right || std::floor(texel[3]) != left ||
                    std::abs((texel[1] - right) / .999f - g) > .003f ||
                    std::abs((texel[3] - left) / .9f - .5f) > .003f) {
                    std::fprintf(stderr, "move=%.9g turn=%.9g expected L/R=%d/%d got=%.9g/%.9g\n",
                                 move, turn, left, right, texel[3], texel[1]);
                    return 1;
                }
            }
        }
    }
    std::printf("%d carries repaired, %d byte-identical\n", repaired, unchanged);
    return repaired == 0 || unchanged == 0;
}
""".replace("HEADER", source[start:end])

with tempfile.TemporaryDirectory() as directory:
    exe = Path(directory) / "skin_green"
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-O2", "-x", "c++",
                    "-", "-o", exe], input=fixture, text=True, check=True)
    subprocess.run([exe], check=True)
