// SPDX-License-Identifier: MIT
// Reader for the watch.in instrumented, no-device CSD membership experiment.
#include <charconv>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using std::string;
using std::to_string;
using Lines = std::vector<string>;
struct Mismatch : std::runtime_error { using std::runtime_error::runtime_error; };
static void expect(bool pass, size_t line) {
    if (!pass) throw Mismatch("mismatch at line " + to_string(line));
}

struct Cursor {
    std::string_view text;
    size_t line;
    void eat(std::string_view field) {
        expect(text.substr(0, field.size()) == field, line);
        text.remove_prefix(field.size());
    }
    uint32_t handle() {
        uint32_t n = 0;
        expect(!text.empty() && text.front() != '0', line);
        const auto end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data(), end, n);
        expect(parsed.ec == std::errc{} && n != 0, line);
        text.remove_prefix(parsed.ptr - text.data());
        return n;
    }
    uint32_t allocation() {
        eat("RES_ALLOC ");
        const auto n = handle();
        eat(" address=0");
        expect(text.empty(), line);
        return n;
    }
};

static unsigned check(const Lines &rows, bool sample, bool fixed) {
    const unsigned count = sample ? 32 : 16;
    expect(rows.size() == 5 * count + 3, rows.size() + 1);
    expect(rows[0] == "PARTIAL_BEGIN", 1);
    unsigned missing = 0;
    for (unsigned i = 0; i < count; ++i) {
        const unsigned flags = i % 4, high = i / 4 % 2;
        const unsigned read = sample ? i / 8 % 2 : 1, texel = i / (count / 2);
        const unsigned b = 1 + 5 * i;
        expect(rows[b] == "RES_BEGIN sampled=" + to_string(sample) +
               " texel=" + to_string(texel) + " read=" + to_string(read) +
               " high=" + to_string(high) + " uab=" + to_string(flags % 2) +
               " partial=" + to_string(flags / 2), b + 1);
        const auto input = Cursor{rows[b+1], b+2}.allocation();
        const auto output = Cursor{rows[b+2], b+3}.allocation();
        expect(input != output, b + 3);
        Cursor csd{rows[b+3], b+4};
        csd.eat("RES_CSD");
        std::set<uint32_t> ids;
        while (!csd.text.empty()) {
            csd.eat(" ");
            expect(ids.insert(csd.handle()).second, csd.line);
        }
        const bool absent = ids.count(input) == 0;
        expect(absent == (!fixed && texel && flags != 0) && ids.count(output) &&
               ids.size() == (absent ? 4u : 5u), csd.line);
        missing += absent;
        expect(rows[b+4] == "RES_END", b + 5);
    }
    const string mode = sample ? "sample-after" : "partial-after";
    expect(rows[rows.size()-2] == "PARTIAL_PASS mode=" + mode +
           " pipelines=32 comparisons=8 mock_only=1", rows.size()-1);
    expect(rows.back() == "OFFLINE_COMPILE_OK", rows.size());
    return missing;
}

static unsigned challenge(const Lines &good, bool sample, bool fixed) {
    unsigned refused = 0;
    auto reject = [&](const Lines &test, bool arm) {
        try { check(test, sample, arm); }
        catch (const Mismatch &) { ++refused; return; }
        throw std::runtime_error("accepted a changed record");
    };
    Lines rows = good;
    reject(rows, !fixed);
    rows.pop_back(); reject(rows, fixed);
    rows = good; rows.push_back(""); reject(rows, fixed);
    rows = good; std::swap(rows[1], rows[6]); reject(rows, fixed);
    rows = good; rows[3] = rows[2]; reject(rows, fixed);
    rows = good; rows[2].back() = '1'; reject(rows, fixed);
    // Fresh labels and arbitrary handle order must also pass.
    rows = good;
    rows[2] = "RES_ALLOC 99 address=0";
    rows[3] = "RES_ALLOC 42 address=0";
    rows[4] = "RES_CSD 8 42 999 99 5";
    check(rows, sample, fixed);
    for (const char *bad : {"8 42 999 77 5", "8 6 999 99 5", "8 42 8 99 5",
                            "8 42 99 5", "8 42 999 99 5 1", "8 42 0 99 5",
                            "8 42 01 99 5", "8 42 4294967296 99 5", "8 42 999 99 5 "}) {
        rows[4] = string("RES_CSD ") + bad;
        reject(rows, fixed);
    }
    for (int offset : {6, 11, 16}) {
        const int b=offset+(sample?80:40);
        rows = good;
        rows[b+1] = "RES_ALLOC 99 address=0";
        rows[b+2] = "RES_ALLOC 42 address=0";
        rows[b+3] = fixed ? "RES_CSD 8 42 999 5" : "RES_CSD 8 42 999 99 5";
        reject(rows, fixed);
    }
    return refused;
}

int main(int argc, char **argv) try {
    if (argc != 3 || (string(argv[1]) != "mixed" && string(argv[1]) != "fixed"))
        throw std::runtime_error("usage: triples mixed|fixed DIR/STEM");
    const bool fixed = string(argv[1]) == "fixed";
    unsigned missing = 0, rejected = 0;
    for (bool sample : {false, true}) for (int repeat : {1, 2}) {
        const auto file = string(argv[2]) + (sample ? ".sample." : ".partial.") +
                          to_string(repeat) + ".out";
        std::ifstream in(file, std::ios::binary);
        if (!in) throw std::runtime_error("cannot open " + file);
        Lines rows;
        for (string line; std::getline(in, line);) {
            if (in.eof()) throw std::runtime_error("missing final LF in " + file);
            rows.push_back(line);
        }
        if (!in.eof() || in.bad()) throw std::runtime_error("read failed " + file);
        try {
            missing += check(rows, sample, fixed);
            rejected += challenge(rows, sample, fixed);
        } catch (const Mismatch &e) { throw std::runtime_error(file + " " + e.what()); }
    }
    std::cout << "PASS mode=" << argv[1] << " mock_only=1 dispatches=96 controls=24"
              << " input_missing=" << missing << " output_missing=0 rejected=" << rejected << '\n';
} catch (const std::exception &e) {
    std::cerr << "FAIL " << e.what() << '\n';
    return 1;
}
