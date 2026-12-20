// Compare the trace-only patch's two VPM configurations against the normal
// compilation path. Ignore unrelated Mesa diagnostics but never extra probes.
#include <array>
#include <fstream>
#include <iostream>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

static void require(bool ok, const std::string &why) {
    if (!ok) throw std::runtime_error(why);
}

static std::vector<std::string> rows(const std::string &file) {
    std::ifstream input(file);
    require(input.good(), file);
    std::vector<std::string> out;
    bool device = false;
    for (std::string s; std::getline(input,s);) {
        if (s.find("PROBE_DEVICE name=V3D 7.1.10.2 api=1.4.") == 0) {
            require(!device && out.empty(), file + " duplicate or late device");
            device = true;
        } else {
            require(s.find("PROBE_") == std::string::npos, file + " " + s);
        }
        if (s.find("VPM ") == 0 || s.find("PROBE ") == 0) out.push_back(s);
    }
    require(input.eof() && device, file + " missing device or incomplete read");
    return out;
}

int main(int argc, char **argv) try {
    require(argc == 2, "verify result-directory");
    std::string root = std::string(argv[1]) + "/";
    const std::array<unsigned,4> sizes{0,3,4,32};
    std::array<std::string,4> capture;
    const std::string zero = "VPM tess=0 points=0 origin=0 ";
    for (const std::string mode : {"control","candidate","reversed","repeat","clean"}) {
        const bool defect = mode == "control" || mode == "reversed";
        const auto lines = rows(root + mode + ".err");
        std::ifstream api(root + mode + ".out");
        const bool traced = mode != "clean";
        require(lines.size() == (traced ? 24u : 12u), mode + " expected 12 creations");
        unsigned n = 0, mismatches = 0;
        for (unsigned id=0; id<sizes.size(); ++id) {
            std::string row;
            std::getline(api,row);
            const std::string expected = "ROUNDTRIP id=" + std::to_string(id)
                + " stages=" + (id ? "4" : "2") + " points=" + std::to_string(sizes[id])
                + " origin=" + std::to_string(id==2) + " bytes=[1-9][0-9]* key_bytes=32";
            require(std::regex_match(row, std::regex(expected)), mode + " bad round trip " + row);
            std::string fields = " tess=" + std::to_string(id != 0)
                + " points=" + std::to_string(sizes[id]) + " origin=" + std::to_string(id == 2);
            for (const std::string route : {"capture","direct","import"}) {
                std::string label = mode + " " + std::to_string(id) + " " + route;
                require(lines[n++] == "PROBE id=" + std::to_string(id) + " route=" + route
                    + fields + " explicit=" + std::to_string(id >= 2), label + " order");
                if (!traced) continue;
                const auto &v = lines[n++];
                bool bad = defect && id && route != "capture";
                std::string prefix = bad ? zero : "VPM" + fields + " ";
                require(v.find(prefix)==0, label + " state " + v);
                std::istringstream packets(v.substr(prefix.size()));
                for (int phase=0; phase<2; ++phase) {
                    for (int word=0; word<12; ++word) {
                        unsigned value;
                        require(bool(packets >> value), label + " field");
                        if (word != 11) require(packets.get()==',', label + " comma");
                        else if (phase==0) require(packets.get()==' ', label + " separator");
                    }
                }
                require(packets.eof(), label + " extra fields");
                if (route == "capture" && mode == "control") capture[id] = v;
                require((v != capture[id]) == bad, label + " VPM and state");
                mismatches += bad;
            }
        }
        std::string end;
        std::getline(api,end);
        require(end == "API_ROUNDTRIP_OK cases=4 pipelines=12 submissions=0 driver_state=external_trace_required"
                && api.peek()==EOF, mode + " incomplete or extra API output");
        if (traced)
            std::cout << mode << " creations=12 replay_disagreements=" << mismatches << '\n';
        else std::cout << mode << " creations=12 API only\n";
    }
    require(rows(root+"control.err")==rows(root+"reversed.err"), "rollback");
    require(rows(root+"candidate.err")==rows(root+"repeat.err"), "repeat");
    std::cout << "PASS 48 creations, 2 VPM phases, 24 fields per creation\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
}
