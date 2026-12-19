// SPDX-License-Identifier: MIT
// Reconcile noncompact Vulkan QPA with the original case selection. No GPU access.
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <libxml/parser.h>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
using namespace std;
namespace fs = std::filesystem;
using Names = unordered_map<string, size_t>;
static void require(bool ok, const string &s) {
    if (!ok)
        throw runtime_error(s);
}
static size_t number(string_view s) {
    size_t n = 0;
    auto z = from_chars(s.data(), s.data() + s.size(), n);
    require(z.ec == errc{} && z.ptr == s.data() + s.size() && n > 0, "bad ordinal");
    return n;
}
static ifstream file(const fs::path &p) {
    require(fs::is_regular_file(fs::symlink_status(p)), "non-regular input " + p.string());
    ifstream f(p);
    require(f.good(), "open " + p.string());
    return f;
}
template <class F> static size_t names(const fs::path &path, F visit) {
    auto f = file(path);
    string line;
    size_t n = 0;
    while (getline(f, line)) {
        require(line.starts_with("dEQP-VK.") && line.size() > 8 &&
                    line.find_first_of(" \t\r\n") == string::npos &&
                    line.find(char(0)) == string::npos,
                "invalid case in " + path.string());
        visit(line, ++n);
    }
    require(f.eof() && !f.bad() && n, "empty or incomplete input");
    return n;
}
// Ordinals refer to the unmodified list order, independent of traversal order in CTS.
// The operator verifies the file digests against the published tag first.
static void suite(const fs::path &root, size_t first, size_t count, Names *universe = nullptr) {
    auto index = file(root / "vk-default.txt");
    set<string> parts;
    string part;
    size_t total = 0, emitted = 0;
    while (getline(index, part)) {
        require(part.starts_with("vk-default/") && part.ends_with(".txt") &&
                    part.find("..") == string::npos && parts.insert(part).second,
                "invalid list index");
        auto length = names(root / part, [&](const string &name, size_t) {
            ++total;
            if (universe && !universe->emplace(name, 0).second)
                throw runtime_error("duplicate in mustpass " + name);
            if (count && total >= first && total - first < count) {
                cout << name << '\n';
                ++emitted;
            }
        });
        if (!count && !universe)
            cout << total - length + 1 << '\t' << total << '\t' << length << '\t' << part << '\n';
    }
    require(!index.bad() && index.eof() && parts.size() == 196 && total == 3214543,
            "wrong 1.4.7.2 suite");
    require(count == emitted, "range outside manifest");
    cerr << "INDEX parts=" << parts.size() << " occurrences=" << total << " emitted=" << emitted
         << '\n';
}
// CTS distributes groups, not individual lines. Read its actual lists and
// prove the union and multiplicities before accepting a set of reports.
static void partition(const fs::path &root, const fs::path &lists) {
    Names seen;
    seen.reserve(3214543);
    suite(root, 0, 0, &seen);
    set<string> repeated;
    names(root / "vk-fraction-mandatory-tests.txt", [&](const string &s, size_t) {
        require(seen.contains(s) && repeated.insert(s).second, "invalid mandatory case " + s);
    });
    require(repeated.size() == 23, "invalid mandatory count");
    constexpr size_t fractions = 16;
    size_t rows = 0;
    for (size_t i = 0; i < fractions; ++i) {
        const auto bit = size_t(1) << i;
        auto count = names(lists / (to_string(i) + ".txt"), [&](const string &s, size_t) {
            auto it = seen.find(s);
            if (it == seen.end())
                throw runtime_error("foreign name " + s);
            if ((it->second & bit) || (it->second && !repeated.contains(s)))
                throw runtime_error("unexpected repetition " + s);
            it->second |= bit;
        });
        for (const auto &s : repeated)
            require(seen.at(s) & bit, "missing mandatory case " + s);
        rows += count;
        cout << i << '\t' << count << '\n';
    }
    for (const auto &[s, mask] : seen)
        if (!mask)
            throw runtime_error("missing case " + s);
    require(rows == seen.size() + repeated.size() * (fractions - 1), "wrong total");
    cerr << "PARTITION unique=" << seen.size() << " required_per_fraction=" << repeated.size()
         << " rows=" << rows << '\n';
}
static string property(xmlNode *n, const char *key) {
    xmlChar *val = xmlGetProp(n, BAD_CAST key);
    require(val, "missing XML attribute " + string(key));
    string s(reinterpret_cast<char *>(val));
    xmlFree(val);
    return s;
}
static bool element(const xmlNode *node, const char *name) {
    return node && !node->ns && xmlStrEqual(node->name, BAD_CAST name);
}
static string result(const string &xml, const string &name) {
    require(xml.find("<!DOCTYPE") == string::npos && xml.find(char(0)) == string::npos,
            "invalid XML document");
    unique_ptr<xmlDoc, decltype(&xmlFreeDoc)> doc(
        xmlReadMemory(xml.data(), static_cast<int>(xml.size()), nullptr, nullptr,
                      XML_PARSE_NONET | XML_PARSE_COMPACT | XML_PARSE_NOERROR |
                          XML_PARSE_NOWARNING),
        xmlFreeDoc);
    require(doc && !doc->intSubset && !doc->extSubset, "unreadable XML for " + name);
    auto root = xmlDocGetRootElement(doc.get());
    if (name.empty()) {
        require(element(root, "TestsCasesTime"), "bad time record");
        return {};
    }
    require(element(root, "TestCaseResult") && property(root, "CasePath") == name,
            "XML case mismatch " + name);
    xmlNode *last = nullptr;
    for (auto n = xmlFirstElementChild(root); n; n = xmlNextElementSibling(n)) {
        require(!element(last, "Result"), "multiple or nonterminal results " + name);
        last = n;
    }
    require(element(last, "Result") && !xmlFirstElementChild(last), "invalid result " + name);
    return property(last, "StatusCode");
}
static int check(const string &path, const string &log) {
    Names pending;
    const auto target = names(path, [&](const string &s, size_t n) {
        require(pending.emplace(s, n).second, "duplicate selected name " + s);
    });
    const set<string> statuses = {
        "Pass",         "Fail",          "QualityWarning", "CompatibilityWarning",
        "NotSupported", "ResourceError", "InternalError",  "Crash",
        "Timeout",      "Waiver",        "DeviceLost",     "CapabilityWarning"};
    map<string, size_t> tally;
    auto f = file(log);
    enum { header, session, body, timing, finished } state = header;
    string line, current, xml;
    size_t seen = 0;
    bool timed = false, release = false, elapsed = false;
    constexpr string_view begin = "#beginTestCaseResult ";
    while (getline(f, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty())
            continue;
        if (state == body || state == timing) {
            if (line.starts_with("#terminateTestCaseResult "))
                throw runtime_error(current + " " + line);
            if (line == (state == body ? "#endTestCaseResult" : "#endTestsCasesTime")) {
                auto status = result(xml, current);
                if (state == body) {
                    require(statuses.contains(status), "unrecognized status " + status);
                    auto it = pending.find(current);
                    require(it != pending.end(), "extra or repeated " + current);
                    ++tally[status];
                    ++seen;
                    cout << it->second << '\t' << seen << '\t' << status << '\t' << current << '\n';
                    pending.erase(it);
                }
                state = session;
                current.clear();
                xml.clear();
            } else {
                require(xml.size() + line.size() < 128 * 1024 * 1024, "oversize record " + current);
                xml.append(line).push_back('\n');
            }
        } else if (state == header && line.starts_with("#sessionInfo ")) {
            if (line.starts_with("#sessionInfo releaseName ")) {
                require(!release, "multiple releases");
                require(line == "#sessionInfo releaseName "
                                "vulkan-cts-1.4.7.2-0-gbd3cef040530c66b56a7ad0dbb4d853e44588d5b",
                        "different CTS revision");
                release = true;
                cerr << line << '\n';
            }
        } else if (state == header && line == "#beginSession" && release)
            state = session;
        else if (state == session && !timed && !elapsed && line.starts_with(begin)) {
            current = line.substr(begin.size());
            require(pending.contains(current), "unexpected " + current);
            state = body;
        } else if (state == session && !timed && !elapsed && line == "#beginTestsCasesTime") {
            timed = true;
            state = timing;
        } else if (state == session && !elapsed && seen && line.starts_with("Run took ") &&
                   line.ends_with(" seconds")) {
            auto t = line.substr(9, line.size() - 17);
            auto point = t.find('.');
            require(!t.empty() && point > 0 && point < t.size() && point + 3 == t.size() &&
                        t.find_last_of('.') == point &&
                        t.find_first_not_of("0123456789.") == string::npos,
                    "bad time trailer");
            elapsed = true;
        } else if (state == session && line == "#endSession")
            state = finished;
        else
            throw runtime_error("unexpected QPA record " + line.substr(0, 120));
    }
    cerr << "COVERAGE expected=" << target << " observed=" << seen << " missing=" << pending.size();
    for (auto &[k, n] : tally)
        cerr << " " << k << "=" << n;
    cerr << '\n';
    require(f.eof() && !f.bad() && state == finished && pending.empty(),
            "incomplete QPA " + current);
    // A full report with a non-Pass is distinguishable from a malformed or interrupted report.
    return tally["Pass"] == target ? 0 : 2;
}
int main(int argc, char **argv) try {
    int code = 0;
    if (argc == 3 && string_view(argv[1]) == "index")
        suite(argv[2], 0, 0);
    else if (argc == 5 && string_view(argv[1]) == "range")
        suite(argv[2], number(argv[3]), number(argv[4]));
    else if (argc == 4 && string_view(argv[1]) == "check")
        code = check(argv[2], argv[3]);
    else if (argc == 4 && string_view(argv[1]) == "partition")
        partition(argv[2], argv[3]);
    else
        throw runtime_error(
            "use index DIR, range DIR FIRST COUNT, partition DIR LISTS, or check CASES QPA");
    require(cout.flush().good(), "output failure");
    return code;
} catch (const exception &e) {
    cerr << "STOP " << e.what() << '\n';
    return 1;
}
