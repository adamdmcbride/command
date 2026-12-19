// SPDX-License-Identifier: MIT
// Check independent worker and layer receipts for a bounded live relay run.
// Invocations can request empty masks. Speculation can also produce unused
// answers, so neither counter is a substitute for actual query consumption.
#include "relay_layout.h"
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using Count = uint64_t;
using Fields = std::map<std::string, std::string>;
using Totals = std::array<Count, 4>;

static void check(bool valid, const std::string &what) {
    if (!valid) throw std::runtime_error(what);
}
static Count number(const std::string &str) {
    check(!str.empty() && str.find_first_not_of("0123456789") == str.npos, "bad counter");
    return std::stoull(str);
}
static Fields parse(const std::string &line) {
    std::istringstream split(line);
    std::string token;
    Fields fields;
    while (split >> token) {
        auto i = token.find('=');
        if (i != token.npos)
            check(fields.emplace(token.substr(0, i), token.substr(i + 1)).second, "duplicate field");
    }
    return fields;
}
static Totals counters(const Fields &f) {
    Totals a{number(f.at("requested")), number(f.at("reused")),
             number(f.at("triangle_hits")), number(f.at("fallback"))};
    check(a[0] <= UINT32_MAX && a[1] <= a[0] && a[2] <= a[1] && a[3] <= a[0] - a[1], "query counts");
    return a;
}

int main(int argc, char **argv) try {
    check(argc == 3 || argc == 4 || (argc == 5 && std::string(argv[4]) == "--no-fallback"), "check-relay run-folder expected-vendor:device [required-group [--no-fallback]]");
    fs::path dir(argv[1]);
    std::string rc, line;
    check(bool(std::ifstream(dir/"rc") >> rc) && rc == "0", "application failed");
    std::ifstream worker(dir/"worker.log"), layer(dir/"layer.log");
    check(worker && layer, "missing logs");
    Count batches = 0, rays = 0, device = 0, summary = 0;
    std::vector<Count> events;
    Count eventTotal=0, matched=0;
    bool closed = false, received = false;
    while (std::getline(worker, line)) {
        if (line.rfind("device=", 0) == 0) {
            auto f = parse(line);
            check(f.at("pci") == argv[2] && f.at("pci").rfind("10005:",0) != 0, "unexpected GPU");
            ++device;
        }
        if (line.rfind("candidate_events=",0) == 0) {
            Count n = number(parse(line).at("candidate_events"));
            check(!closed && batches && n > 0 && n <= relay_layout::eventLimit, "bad worker candidate count");
            events.push_back(n);
            eventTotal += n;
        }
        if (line.rfind("completed_batches=",0) == 0) {
            auto f = parse(line);
            check(!closed && batches && number(f.at("completed_batches")) == batches &&
                number(f.at("rays")) == rays, "worker totals");
            closed = true;
        } else if (line.find(" rays=") != line.npos || line.rfind("rays=",0) == 0) {
            check(device && !closed, "missing device or out-of-order batch");
            rays += number(parse(line).at("rays"));
            ++batches;
        }
    }
    check(closed, "incomplete worker log");
    Totals actual{}, sum{};
    std::set<Count> groups;
    while (std::getline(layer, line)) {
        check(line.rfind("relay_error",0) != 0, "worker error");
        if (line.rfind("candidate_batch ",0) == 0) {
            auto f = parse(line);
            check(!received && matched < events.size() && number(f.at("count")) == events[matched] &&
                  number(f.at("group")) < 32, "candidate transport mismatch");
            ++matched;
        }
        if (line.rfind("relay batches=",0) == 0) {
            auto f = parse(line);
            check(!received && number(f.at("batches")) == batches &&
                number(f.at("sent")) == rays, "inconsistent transport");
            actual = counters(f);
            received = true;
        } else if (line.rfind("relay_group=",0) == 0) {
            auto f = parse(line);
            auto group = number(f.at("relay_group"));
            auto a = counters(f);
            check(groups.insert(group).second, "duplicate group");
            for (size_t i = 0; i < sum.size(); ++i) sum[i] += a[i];
            if (argc >= 4 && group == number(argv[3])) check(a[1] > 0, "group unused");
            std::cout << line << "\n";
        } else if (line.rfind("summary ",0) == 0) {
            auto f = parse(line);
            check(number(f.at("errors")) == 0 && number(f.at("dispatches")) > 0 &&
                number(f.at("tlas")) > 0, "failed query dispatches");
            ++summary;
        }
    }
    check(matched == events.size(), "missing candidate batch");
    check(received && summary == 1 && actual[1] && actual[2], "no GPU hits consumed");
    if (argc == 5) check(actual[3] == 0, "CPU traversal fallback");
    if (argc >= 4) check(groups.count(number(argv[3])) != 0, "missing group");
    check(groups.empty() || sum == actual, "inconsistent per-group totals");
    std::cout << "pci=" << argv[2] << " batches=" << batches << " sent=" << rays
              << " requested=" << actual[0] << " reused=" << actual[1] << " hits=" << actual[2]
              << " fallback=" << actual[3] << " bypassed=" << actual[0]-actual[1]-actual[3]
              << " candidate_events=" << eventTotal << "\n";
} catch (const std::exception &e) {
    std::cerr << e.what() << "\n";
    return 1;
}
