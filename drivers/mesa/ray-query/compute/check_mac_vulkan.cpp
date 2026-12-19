// SPDX-License-Identifier: MIT
// Check actual game, loader and layer receipts before reporting any M5 timing.
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using std::string;
static void require(bool ok, const string &message) {
    if (!ok) throw std::runtime_error(message);
}
static string read(const fs::path &file) {
    std::ifstream input(file);
    require(bool(input), "Missing " + file.string());
    return {std::istreambuf_iterator<char>(input), {}};
}
static bool has(const string &source, const string &token) {
    return source.find(token) != string::npos;
}
static double median(std::vector<double> v) {
    require(v.size() == 4 || v.size() == 2, "Incomplete timing series");
    std::sort(v.begin(), v.end());
    return (v[v.size()/2 - 1] + v[v.size()/2]) / 2;
}

int main(int argc, char **argv) try {
    const bool ordered=argc>=4 && string(argv[2])=="--ordered-series";
    const bool series=ordered || (argc>=4 && string(argv[2])=="--series");
    const bool steady=series || (argc==3 && string(argv[2])=="--steady");
    require(argc == 2 || steady, "Usage: check-mac-vulkan log-directory [--steady | --series batch [jobs...] | --ordered-series batch jobs...]");
    const fs::path root(argv[1]);
    const string tag=series ? argv[3] : "";
    const auto batch = read(root / (series ? tag+".log" : steady ? "steady89.txt" : "bench89.txt"));
    const auto verified = read(root / (series ? "verified-"+tag : steady ? "stable-verified" : "verified-all"));
    require(std::count(verified.begin(),verified.end(),'\n') == 55 && !has(verified, "FAILED") &&
            has(verified, "game/q2rtx: OK") && has(verified, "pak0.pak: OK"), "asset verification");
    const auto hashes = read(root / (series ? "runtime-"+tag+".sha256" : "runtime.sha256"));
    if(series)require(has(hashes,"0bcd62c6b3bcba4ef7c82344da3eb058892bb00b56b75ac6a6e7c8765a208c85  bin/") &&
                      has(hashes,"f9879e00377a18f3ca7322d5a55be773b837c580764cf0b8429f83325acd7f7b  ../mac89/game/q2rtx"),
                      "unexpected game or loader");
    if (steady&&!series) require(hashes == read(root / "stable-runtime.sha256"), "different binaries");
    require(has(hashes, "440c136fe7263b909176811f1992ed7deda1adde9c9dddb0dd61104996ea6f7e  icd/") &&
            has(hashes, "ca15e731a62214422c628f0dfd7eb22315924cbb40a5247595b57bd927599d4b  layer/"),
            "unexpected benchmark binaries");
    // Retain separate MSL dumps and positive GPU counter evidence. Neither
    // logging nor the counter atomics is enabled for the timed workload.
    if(!series)for (string proof : {"ap1","cp1"}) {
        bool compute = proof == "cp1";
        const auto msl = read(root / proof / "out"), layer = read(root / proof / "layer.log");
        require(has(msl, "kernel ") && has(msl, "raytracing::intersection_query<") != compute &&
                has(msl, ".next()") != compute && !has(msl, "raytracing::intersector<") &&
                has(layer, "first_query_grid=60x68x2") && has(layer, "tlas=30 dispatches=75 vendor=0") &&
                has(layer, " errors=0\n") && read(root / proof / "rc") == "0\n", proof + " shader or dispatch failure");
        if (compute) require(std::regex_search(layer, std::regex("gpu rays=[1-9][0-9]* commits=[1-9][0-9]*")),
                             "missing compute counters");
    }
    const auto driver = read(root / "driver.txt");
    require(has(driver, "Apple M5 Max") && has(driver, "KosmicKrisp") &&
            has(driver, "Mesa 27.0.0-devel"), "Unexpected Vulkan device or driver");
    string settings;
    size_t pos = 0;
    std::array<std::vector<double>, 2> fps;
    std::cout << std::fixed << std::setprecision(6);
    const std::vector<string> normal{"as1","cs1","cs2","as2","at1","ct1","ct2","at2","ct3","at3","at4","ct4"};
    const std::vector<string> controlled{"as3","cs3","cs4","as4","ct5","at5","at6","ct6"};
    std::map<string,string> layers;
    auto runs=steady ? controlled : normal;
    if(series){
        runs.clear();
        std::istringstream input(batch);
        string line;
        while(std::getline(input,line))if(line.rfind("begin ",0)==0){
            auto name=line.substr(6,line.find(' ',6)-6);
            require(std::regex_match(name,std::regex("[ac][ts][a-z0-9]+")) &&
                    std::find(runs.begin(),runs.end(),name)==runs.end(),"Unexpected or duplicate job");
            runs.push_back(name);
        }
        require(!runs.empty(),"Empty series");
        if(ordered)require(argc>4,"Missing expected job list");
        if(argc>4)require(runs==std::vector<string>(argv+4,argv+argc),"Incomplete or reordered series");
        std::cout<<"job\tmode\tfps\tbuilds\tlayer_sha256\n";
    }
    for (const auto &id : runs) {
        const auto dir = root / id, base = dir / "quake2rtx/baseq2";
        const bool command = id[0] == 'c', timed = id[1] == 't';
        const auto check = [&](bool ok, const string &what) { require(ok, id + " " + what); };
        pos = batch.find("begin " + id + " ", pos);
        check(pos != string::npos, "wrong order");
        const auto layer = read(dir / "layer.log"), game = read(base / "logs/console.log");
        const auto lib = read(dir / "out"), args = read(dir / "args");
        check(read(dir / "rc") == "0\n" && !has(game, "FATAL") && !has(game, "Device lost"), "failed");
        const auto digest=series ? read(dir/"digest") : "";
        string dll="/layer/libcommand_compute.dylib";
        if(series){
            std::smatch path;
            check(std::regex_match(digest,path,std::regex(
                "([0-9a-f]{64})  /[^\\n]+(/[^/]+/[^/]+/libcommand_compute[.]dylib)\\n")), "invalid layer receipt");
            dll=path[2].str();
            // dyld resolves directory symlinks. On the recording host verify
            // the full resolved file as well as the original per-run digest.
            if (!has(lib,dll)) {
                const fs::path requested=digest.substr(66,digest.size()-67);
                const auto resolved=fs::canonical(requested).string();
                check(has(lib," "+resolved+"\n"),"resolved layer absent from loader log");
                dll=resolved;
            }
            check(layers.emplace(dll,path[1].str()).first->second==path[1].str(),"layer changed during series");
        }
        check(has(lib, "/bin/libvulkan.1.4.363.dylib") && has(lib, "/icd/libvulkan_kosmickrisp.dylib") &&
              has(lib,dll) && !has(lib, "libMoltenVK"), "loader or ICD");
        if(ordered){
            check(has(layer,"native_build_scratch_order=1\n")==!command,"wrong scratch ordering mode");
            check(!has(layer,"trace_frame=") && !has(layer,"trace_module="),"diagnostic query instrumentation");
        }
        check(has(layer, "device=Apple M5 Max") && has(game, "Picked physical device 0: Apple M5 Max") &&
              has(game, "Using VK_KHR_ray_query") && has(game, "loading demo2"), "wrong GPU or demo");
        // The observed number of bottom-level builds varies between repeats.
        // Keep those counts in the receipt and check the exact frame-dependent work.
        const bool profile=has(layer,"profile period_ns=");
        if(profile){
            check(series&&timed&&has(layer,"missing=0 overflow=0 result=0")&&has(layer," split=1")&&
                  !has(layer,"profile_error")&&!has(layer,"p50_ms=0.00000"), "invalid GPU timestamps");
            check(has(layer,"profile samples=4505 skip=479 ") &&
                  has(layer,"profile type=blas id=0 n=576 ") && has(layer,"profile type=tlas id=0 n=575 "),
                  "incomplete profile");
            for(int group:{0,1,2,4,5})
                check(has(layer,"profile type=query id="+std::to_string(group)+" n=575 "),"missing pass");
        }
        std::smatch summary;
        check(has(layer, "optional_statistics=disabled") && has(layer, "first_query_grid=60x68x2") &&
              std::regex_search(layer, summary, std::regex("summary modules=4 builds=([0-9]+) tlas=1262 dispatches=3155 vendor=0 submits=[1-9][0-9]* presents=[1-9][0-9]* errors=0\\n$")) &&
              std::stoi(summary[1]) > 1262 &&
              !has(layer, "gpu rays=") && !has(layer, "fold_group"), "workload or instrumentation");
        check(has(layer, command ? "create_device=0 adapter=compute proof=0" : "create_device=0 adapter=pass proof=0") &&
              has(layer, "first_compute_build=1") == command && has(layer, "first_sorted_blas=") == command &&
              has(layer, "native_query bytes=") != command && has(layer, "lower_query bytes=") == command,
              "wrong traversal");
        check(has(args, timed ? "+demo q2demo1 +wait 664 +quit" :
              steady ? "+demo q2demo1 +wait 60 +screenshot +wait 60 +screenshot +wait 90 +screenshot +wait 90 +screenshot +wait 100 +screenshot +wait 100 +screenshot +wait 100 +screenshot +wait 64 +quit" :
              "+demo q2demo1 +wait 120 +screenshot +wait 180 +screenshot +wait 200 +screenshot +wait 164 +quit"),
              "wrong capture sequence");
        auto cfg = read(base / "q2config.cfg");
        for (string token : {"vid_geometry \"640x360\"", "viewsize \"75\"", "vid_vsync \"0\"",
                            "vid_rtx \"1\"", "drs_enable \"0\"", "pt_num_bounce_rays \"1\"",
                            "pt_caustics \"1\"", "ray_tracing_api \"query\"", "vid_hdr \"0\""})
            check(has(cfg, "seta " + token + "\n"), "wrong " + token);
        check(has(cfg, steady ? "seta scr_showitemname \"2\"" : "seta scr_showitemname \"1\""), "HUD setting");
        // The game generates a new player name on each fresh profile.
        cfg = std::regex_replace(cfg, std::regex("\nseta name \"Player-[0-9]+\"\n"), "\n");
        if (settings.empty()) settings = cfg;
        check(settings == cfg, "settings differ");
        size_t count = 0;
        if (fs::is_directory(base / "screenshots"))
            for (const auto &p : fs::directory_iterator(base / "screenshots"))
                if (p.path().extension() == ".png") ++count;
        check(count == (timed ? 0 : steady ? 7 : 3), "screenshot count");
        std::smatch m;
        check(std::regex_search(game, m, std::regex(" 631 frames, ([0-9.]+) seconds: ([0-9.]+) fps")), "short demo");
        const double rate = std::stod(m[2]);
        check(rate > 0 && std::abs(std::stod(m[1]) - 631.0/rate) < .006, "invalid elapsed time");
        if(series){
            std::cout<<id<<'\t'<<(profile?"profile":timed?"timing":"image")<<'\t'
                     <<(timed&&!profile?m[2].str():"-")<<'\t'<<summary[1]<<'\t'<<digest.substr(0,64)<<'\n';
            continue;
        }
        if (!timed) continue;
        fps[command].push_back(rate);
        std::cout << id << '\t' << rate << '\t' << 1000/rate << '\t' << summary[1] << '\n';
    }
    if(series)return 0;
    const double a = median(fps[0]), c = median(fps[1]);
    std::cout << "apple_median_fps\t" << a << "\ncommand_median_fps\t" << c
              << "\ncommand_fps_delta_pct\t" << 100*(c/a - 1)
              << "\napple_speedup\t" << a/c << '\n';
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
