// SPDX-License-Identifier: MIT
// ./clsim_check guarded < after.stderr   or   ./clsim_check control < before.stderr
#include <iostream>
#include <sstream>
#include <string>

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    const bool control = std::string(argv[1]) == "control";
    if (!control && std::string(argv[1]) != "guarded") return 2;
    constexpr const char *names[] = {"ac", "bc", "plain"};
    constexpr unsigned widths[] = {9, 19, 39};
    std::string line;
    unsigned row = 0, phase = 0;
    while (std::getline(std::cin, line)) {
        if (line.find("CLSIM_") == std::string::npos) continue;
        if (row >= 9) return 3;
        const unsigned width = widths[row % 3];
        const bool barrier = row < 6;
        const auto key = std::string(names[row / 3]) + " " + std::to_string(width);
        if (phase == 0) {
            if (line != "CLSIM_BEGIN " + key + " 1111") return 4;
            phase = 1;
        } else if (phase == 1) {
            unsigned cl, tsy, eligible, threads, n, w, packed, batches, total, cfg3, cfg4;
            std::istringstream s(line);
            std::string tag, extra;
            if (!(s >> tag >> cl >> tsy >> eligible >> threads >> n >> w >> packed
                    >> batches >> total >> cfg3 >> cfg4) || tag != "CLSIM_CSD" || (s >> extra)) return 5;
            // Exact optima for the V3D 7.1.10.2 selector with this matrix.
            constexpr unsigned packed2[] = {16, 5, 2};
            constexpr unsigned packed4[] = {16, 16, 9};
            const unsigned original = (threads == 2 ? packed2 : packed4)[row % 3];
            const unsigned expected = !barrier ? 16 : control ? original : 1;
            if (cl != 1 || tsy != unsigned(barrier) || eligible != 1 ||
                (threads != 2 && threads != 4) || n != 1111 || w != width ||
                packed != expected) {
                std::cerr << "PACKING_REFUSED " << key << " " << line << '\n';
                return 6;
            }
            const unsigned full = (w*packed + 15) / 16;
            const unsigned all = (n/packed)*full + ((n%packed)*w + 15)/16;
            const unsigned fields = (w & 0xff) | ((packed%16) << 8) | ((full-1) << 12);
            if (cfg3 != fields || batches != full || total != all || cfg4 != all) return 7;
            std::cout << key << " packed=" << packed << " batches=" << all << '\n';
            phase = 2;
        } else {
            if (line != "CLSIM_PACKET_END " + key) return 8;
            ++row;
            phase = 0;
        }
    }
    if (std::cin.bad() || row != 9 || phase != 0) return 9;
    std::cout << "CLSIM_PACKING_OK mode=" << argv[1] << " barriers=6 plain=3 readbacks=0\n";
}
