// SPDX-License-Identifier: MIT
// Read the exact no-device b1220 streams. No device or GL library required.
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {
using std::string;
string read(const string &file) {
    std::ifstream input(file, std::ios::binary);
    std::ostringstream data;
    if (!input || !(data << input.rdbuf()) || input.bad()) throw file;
    return data.str();
}
string hooks(bool fixed) {
    // The shim does not implement patch 0006's priority-mask query.
    string expected = "MESA: error: Unknown DRM_IOCTL_V3D_GET_PARAM 4096\n";
    if (fixed) return expected;
    for (unsigned api=0; api<2; ++api) {
        for (unsigned clear=0; clear<16; ++clear) {
            expected += "HOOK_CLEAR\n";
            // First clear goes through the tile buffer. Subsequent clears
            // need a blitter draw because a draw has touched the attachment.
            if (clear==0) expected += "HOOK_COLOR\n";
            for (unsigned i=0; i<16u+(clear!=0); ++i) {
                expected += "HOOK_DRAW\n";
                for (unsigned rt=0; rt<8; ++rt) expected += "HOOK_MASK\n";
            }
        }
    }
    return expected;
}
string planes(bool fixed) {
    string expected = "PLANES stale=0 missed=0 surplus=0\n"
                      "SHADOW checks=1431 stale=0 missed=0 surplus=0\n";
    for (int shared : {0,1}) {
        expected += "CHROMA shared=" + std::to_string(shared) + " rows=512 ";
        expected += fixed ?
            "stale=0 missed=0 extra_load=0 extra_store=0 loads=288 stores=448 fail_mask=0000\n" :
            "stale=192 missed=192 extra_load=64 extra_store=64 loads=160 stores=512 fail_mask=1f2c\n";
    }
    return expected;
}
constexpr auto contexts =
    "TRACE api=GL draws=256 clears=16 renderer=V3D 7.1.10.2 version=4.6 (Core Profile) Mesa 27.0.0-devel (git-5040b58efe)\n"
    "TRACE api=ES draws=256 clears=16 renderer=V3D 7.1.10.2 version=OpenGL ES 3.2 Mesa 27.0.0-devel (git-5040b58efe)\n";
}

int main(int argc, char **argv) try {
    if (argc!=2) return 2;
    const string dir=string(argv[1])+"/";
    for (const string arm : {"prior","fixed","reverted"}) {
        bool fixed=arm=="fixed";
        for (auto rep : {".1",".2"}) {
            const string path=dir+arm+rep;
            if (read(path)!=planes(fixed)) throw path;
            if (read(path+".out")!=planes(fixed)+contexts) throw path+".out";
            if (read(path+".err")!=hooks(fixed)) throw path+".err";
        }
    }
    const string path="  mc-build-pf/src/gallium/targets/dri/libgallium-27.0.0-devel.so\n";
    for (const string arm : {"prior","fixed","reverted"}) {
        const string clean=arm=="fixed" ?
            "960af1e7cabdd86bd7c39d3cb5f58b5482abaf65dcaa30354ec39d89311f5b3e" :
            "66dc3668b6b579f84ad28d880b0fcc7e61e44253d60b0410845c154a15c88757";
        const string probe=arm=="fixed" ?
            "7d7e0bd38e01cb7abde1a50afa62911e83b5b0159f18d48747dfbc3b221a1be7" :
            "94dfc98f00d28781eb3c520b451e5f44baa7eeeea4097a764d63f8b761117a50";
        if (read(dir+arm+".sha")!=clean+path || read(dir+arm+"-test.sha")!=probe+path)
            throw arm+" driver receipt";
    }
    std::cout << "CHROMA_REPLAY_PASS stale=384/0/384 extra_transfers=256/0/256 ordinary_hooks=4912/0/4912\n";
} catch (const std::string &file) {
    std::cerr << "CHROMA_REPLAY_FAIL " << file << '\n';
    return 1;
}
