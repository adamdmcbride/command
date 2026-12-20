// C++17. Reads a completed stderr capture, with no Mesa or Vulkan dependency.
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using Lines = std::vector<std::string>;
using std::to_string;
using std::string_view;
constexpr string_view hex = "0123456789abcdef";
constexpr string_view preamble = "MESA: error: Unknown DRM_IOCTL_V3D_GET_PARAM 4096";
constexpr string_view device = "PROBE_DEVICE name=V3D 7.1.10.2 api=1.4.370";
constexpr string_view record = "RECORD bytes=";
constexpr string_view draw = "DRAW bytes=";

struct Trace {
    const Lines &lines;
    size_t pos = 0;

    void require(bool ok, const std::string &why) const {
        if (!ok) throw std::runtime_error("line " + to_string(pos + 1) + " " + why);
    }
    string_view peek() const {
        require(pos < lines.size(), "unexpected end");
        return lines[pos];
    }
    void expect(string_view text) {
        require(peek() == text, "expected " + std::string(text));
        ++pos;
    }
};

// v3d_packet.xml 1416-1474. Form the expected bytes independently of
// Mesa's packer. All the omitted fields, including reserved bits, are zero.
std::string little(uint64_t value, unsigned bytes) {
    std::string out;
    for (unsigned i = 0; i < bytes; ++i) {
        out += hex[(value >> 4) & 15];
        out += hex[value & 15];
        value >>= 8;
    }
    return out;
}

std::string parameters(bool lower_left) {
    // Triangle, equal spacing, CCW shader. Upper left reverses winding.
    // TCS always produces three output vertices. The unused GS has one instance.
    const unsigned common = (unsigned(!lower_left) << 6) | (3u << 12) | (1u << 19);
    // Single-patch flush, one patch column, one sector each, 16-way packing.
    // TBG and TPG min segments are encoded minus one. The held1 VPM traces
    // set both TBG minima to 2 and TPG {patches, TCS, TES} to {1, 2, 2}.
    constexpr uint64_t phase =
        1ull | (1ull << 2) | (1ull << 8) | (1ull << 16) | (1ull << 24) |
        (3ull << 36) | (1ull << 38) | (1ull << 40) | (3ull << 49) |
        (1ull << 51) | (1ull << 54) | (1ull << 57);
    return little(common, 4) + little(phase, 8) + little(phase, 8);
}

void shader_record(Trace &t, bool lower_left, bool capture, std::string &reference) {
    auto row = t.peek();
    const auto prefix = std::string(record) + parameters(lower_left) + " relocs=255 codes=";
    t.require(row.substr(0, prefix.size()) == prefix, "expected " + prefix + "<four offsets>");
    // The 20 bytes contain no addresses. The earlier TS record contains
    // eight relocations. Check all eight via the mask and compare the four
    // BO-relative code offsets, never the absolute addresses.
    auto tail = row.substr(prefix.size());
    std::array<uint32_t, 4> offsets{};
    for (size_t i = 0; i < offsets.size(); ++i) {
        const auto end = tail.find(',');
        t.require((end == string_view::npos) == (i == 3), "code offset count");
        const auto field = tail.substr(0, end);
        t.require(!field.empty() && field.size() <= 10, "missing or oversized code offset");
        const auto p = std::from_chars(field.data(), field.data() + field.size(), offsets[i]);
        t.require(p.ec == std::errc{} && p.ptr == field.data() + field.size() &&
                  field == to_string(offsets[i]) && (offsets[i] & 7) == 0,
                  "invalid code offset");
        for (size_t j = 0; j < i; ++j)
            t.require(offsets[j] != offsets[i], "aliased stage offsets");
        if (i != 3) tail.remove_prefix(end + 1);
    }
    if (capture) reference = std::string(row);
    else t.require(row == reference, "replay differs from captured TS record");
    ++t.pos;
}

void counts(Trace &t, unsigned n) {
    std::array<std::string, 4> expected{
        "COUNT stage=tcB n=" + to_string(n), "COUNT stage=tcR n=" + to_string(n),
        "COUNT stage=teB n=3", "COUNT stage=teR n=3"};
    for (size_t i = 0; i < expected.size(); ++i) {
        auto first = expected.begin() + i;
        auto found = std::find(first, expected.end(), t.peek());
        t.require(found != expected.end(), "wrong, duplicate or missing patch count");
        std::iter_swap(first, found);
        ++t.pos;
    }
}

void check(const Lines &lines, bool broken, bool witness) {
    Trace t{lines};
    if (t.peek() == preamble) t.expect(preamble);
    t.expect(device);
    constexpr unsigned points[] = {0, 3, 4, 32};
    for (unsigned id = 0; id < 4; ++id) {
        const unsigned n = points[id];
        const bool lower = id == 2;
        const auto tess = to_string(n != 0);
        std::string reference;
        for (const std::string route : {"capture", "direct", "import"}) {
            const bool blocked = broken && n && route != "capture";
            t.expect("PROBE id=" + to_string(id) + " route=" + route + " tess=" + tess +
                     " points=" + to_string(n) + " origin=" + to_string(lower) +
                     " explicit=" + to_string(id >= 2));
            t.expect("READY topology=" + tess + " tess=" + (blocked ? "0" : tess) +
                     " points=" + to_string(blocked ? 0 : n));
            if (blocked) {
                t.expect("BLOCKED");
            } else {
                if (n && witness) counts(t, n);
                if (n) shader_record(t, lower, route == "capture", reference);
                t.expect(n ? "STATE opcode=65 target=1" : "STATE opcode=64 target=1");
                // Vertex Array Prims, opcode 36. Patch mode encodes N-1.
                const unsigned mode = n ? (32u | (n - 1)) : 4;
                t.expect(std::string(draw) + little(36, 1) + little(mode, 1) +
                         little(n ? n : 3, 4) + little(0, 4));
            }
            t.expect("ENDED");
        }
    }
    t.require(t.pos == lines.size(), "unexpected trailing output");
}

// Mutate a trace only after it has passed. Each refusal is independent.
unsigned mutate(const Lines &original, bool broken, bool witness) {
    unsigned refused = 0;
    auto reject = [&](const Lines &bad) {
        try {
            check(bad, broken, witness);
        } catch (const std::runtime_error &) {
            ++refused;
            return;
        }
        throw std::runtime_error("accepted mutation " + to_string(refused + 1));
    };
    for (size_t i = 0; i < original.size(); ++i) {
        const auto &row = original[i];
        Lines test = original;
        if (row != preamble) {
            test.erase(test.begin() + i);
            reject(test);
        }
        test = original;
        test.insert(test.begin() + i, row);
        reject(test);
        test = original;
        const bool ts = row.find(record) == 0;
        if (ts || row.find(draw) == 0) {
            const auto start = ts ? record.size() : draw.size();
            for (unsigned bit = 0; bit < (ts ? 160u : 80u); ++bit) {
                const auto k = start + bit / 4;
                test[i][k] = hex[hex.find(row[k]) ^ (1u << (bit % 4))];
                reject(test);
                test[i][k] = row[k];
            }
            if (ts) {
                test[i].replace(row.find("relocs=255"), 10, "relocs=254");
                reject(test);
                test[i] = row.substr(0, row.find("codes=")) + "codes=0,8,16,25";
                reject(test);
            }
        } else if (row.find("COUNT ") == 0 || row.find("STATE ") == 0) {
            test[i].back() = '0';
            reject(test);
        }
    }
    return refused;
}
} // namespace

int main(int argc, char **argv) try {
    if ((argc != 4 && argc != 5) ||
        (argc == 5 && string_view(argv[4]) != "--mutate") ||
        (string_view(argv[1]) != "broken" && string_view(argv[1]) != "fixed") ||
        (string_view(argv[2]) != "ordinary" && string_view(argv[2]) != "witness"))
        throw std::runtime_error("usage: check broken|fixed ordinary|witness trace.err [--mutate]");
    std::ifstream input(argv[3], std::ios::binary);
    if (!input) throw std::runtime_error("cannot open trace");
    Lines lines;
    for (std::string row; std::getline(input, row);) {
        if (input.eof() || row.size() > 256 || lines.size() >= 128)
            throw std::runtime_error("incomplete or oversized trace");
        lines.push_back(row);
    }
    if (input.bad() || !input.eof()) throw std::runtime_error("trace read failure");
    const bool broken = string_view(argv[1]) == "broken";
    const bool witness = string_view(argv[2]) == "witness";
    check(lines, broken, witness);
    const unsigned refused = argc == 5 ? mutate(lines, broken, witness) : 0;
    std::cout << "PASS " << argv[1] << ' ' << argv[2] << " pipelines=12 draws="
              << (broken ? 6 : 12) << " blocked=" << (broken ? 6 : 0)
              << " records=" << (broken ? 3 : 9)
              << " counts=" << (witness ? (broken ? 12 : 36) : 0)
              << " mutations_refused=" << refused << '\n';
    return 0;
} catch (const std::exception &e) {
    std::cerr << "REFUSED " << e.what() << '\n';
    return 1;
}
