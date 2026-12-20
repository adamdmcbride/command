// SPDX-License-Identifier: MIT
// Compare every color mask before translation to V3D hardware bit order.
#include <array>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
using std::string;

using Masks = std::vector<std::array<unsigned, 8>>;
static Masks read(const string& path) {
    std::ifstream input(path);
    Masks masks;
    unsigned next = 0;
    for (string line; std::getline(input, line);) {
        std::istringstream row(line);
        string tag, trailing;
        unsigned i, mask;
        if (!(row >> tag >> i >> mask) || tag != "GLMASK" || i != next ||
            mask > 15 || row >> trailing)
            throw std::runtime_error("Malformed mask in " + path);
        if (!i) masks.emplace_back();
        masks.back()[i] = mask;
        next = (i + 1) % 8;
    }
    if (input.bad() || next || masks.empty())
        throw std::runtime_error("No complete mask stream in " + path);
    return masks;
}
int main(int argc, char** argv) try {
    if (argc != 2) return 2;
    for (string kind : {"ordinary", "pls"}) {
        const string root = string(argv[1]) + "/gl.";
        const auto control = read(root + "prior." + kind + ".1.mask");
        for (string arm : {"prior", "fixed"})
            for (string rep : {"1", "2"})
                if (read(root + arm + "." + kind + "." + rep + ".mask") != control)
                    throw std::runtime_error("Changed " + kind + " target masks");
        unsigned selective = 0;
        for (const auto& m : control)
            selective += m[0] == 5 && m[1] == 15;
        if ((kind == "pls" && !selective) || (kind == "ordinary" && control.size() < 512))
            throw std::runtime_error("Insufficient " + kind + " mask coverage");
        std::cout << "MASKS " << kind << " groups=" << control.size()
                  << " masked0_full1=" << selective << '\n';
    }
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
