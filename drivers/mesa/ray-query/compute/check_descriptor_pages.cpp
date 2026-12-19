// SPDX-License-Identifier: MIT
#include "lower.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include "spirv.h"
using namespace std;
namespace fs = std::filesystem;
using U = uint32_t;
using Code = vector<U>;
void require(bool ok, const char *why) {
    if (!ok)
        throw runtime_error(why);
}
int main(int argc, char **argv) try {
    require(argc > 2, "output-directory shader...");
    fs::create_directories(argv[1]);
    int queries = 0, modules = 0, translated = 0, gathers = 0, checked = 0;
    for (int i = 2; i < argc; i++) {
        ifstream f(argv[i], ios::binary | ios::ate);
        auto n = f.tellg();
        require(n > 20 && n % 4 == 0, "module size");
        Code original(size_t(n) / 4);
        f.seekg(0);
        require(bool(f.read(reinterpret_cast<char *>(original.data()), n)), "input");
        auto stage = pageDescriptors(original.data(), original.size());
        translated += !stage.empty();
        modules++;
        auto &s = stage.empty() ? original : stage;
        for (auto address : {0ull, 0x100002000ull}) {
            bool traversal = false;
            auto result = lowerQuery(s.data(), s.size(), address, &traversal);
            if (traversal)
                queries++;
            auto &code = result.empty() ? s : result;
            for (size_t p = 5; p < code.size(); p += code[p] >> 16) {
                auto len = code[p] >> 16, op = code[p] & 65535;
                require(len && p + len <= code.size(), "bad instruction");
                if (op == SpvOpCapability) {
                    auto cap = code.at(p + 1);
                    require(cap != SpvCapabilityRayQueryKHR && cap != SpvCapabilityRuntimeDescriptorArray &&
                                cap != SpvCapabilityStorageBufferArrayNonUniformIndexing &&
                                cap != SpvCapabilityShaderNonUniform &&
                                cap != SpvCapabilitySampledImageArrayNonUniformIndexing,
                            "unsupported capability survived");
                }
                if (op == SpvOpDecorate)
                    require(code.at(p + 2) != SpvDecorationNonUniform, "nonuniform decoration");
                if (op == SpvOpImageGather)
                    gathers++;
            }
            auto dst = fs::path(argv[1]) /
                       ((address ? "proof-" : "normal-") + fs::path(argv[i]).filename().string());
            ofstream out(dst, ios::binary);
            require(bool(out.write(reinterpret_cast<char *>(code.data()), code.size() * 4)), "write");
            checked++;
        }
    }
    cout << "modules=" << modules << " translated=" << translated << " outputs=" << checked
         << " query_outputs=" << queries << " gathers=" << gathers << "\n";
    require(queries > 0 && translated > 0 && checked == modules * 2, "no coverage");
} catch (exception &e) {
    cerr << e.what() << "\n";
    return 1;
}
