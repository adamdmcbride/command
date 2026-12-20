// SPDX-License-Identifier: MIT
// Independent receipt check for counter and timestamp runs of the original game.
// Never infer the physical execution path from frame contents alone.
#include "thermal_pacing.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>
#include <png.h>
using namespace std;
namespace fs = std::filesystem;

void need(bool ok, const char *message) {
    if (!ok)
        throw runtime_error(message);
}
string read(const fs::path &p) {
    ifstream file(p);
    if (!file)
        throw runtime_error(p.string());
    return string(istreambuf_iterator<char>(file), {});
}
// Diagnostic only. Genuine shadows can also be black. Never exclude these
// pixels from the full-frame comparison or use this to modify the image.
size_t largestBlack(const vector<unsigned char> &rgb, unsigned w, unsigned h) {
    vector<unsigned char> black(w * h);
    for (unsigned i = 0; i < black.size(); ++i)
        black[i] = (rgb[i*3] | rgb[i*3+1] | rgb[i*3+2]) == 0;
    vector<unsigned> region;
    auto add = [&](unsigned j) {
        if (black[j]) {
            black[j] = 0;
            region.push_back(j);
        }
    };
    size_t largest = 0;
    for (unsigned i = 0; i < black.size(); ++i) {
        if (!black[i])
            continue;
        region.clear();
        add(i);
        for (size_t j = 0; j < region.size(); ++j) {
            auto p = region[j];
            if (p % w) add(p - 1);
            if (p % w + 1 < w) add(p + 1);
            if (p >= w) add(p - w);
            if (p + w < black.size()) add(p + w);
        }
        largest = max(largest, region.size());
    }
    return largest;
}

void checkTemperature(const string &log) {
    smatch m;
    need(log.find("abort=1") == string::npos && log.find("thermal_end ") == log.rfind("thermal_end ") &&
         regex_search(log, m, regex("(^|\\n)thermal_end samples=([1-9][0-9]*) peak_mc=([0-9]+) "
                                    "pauses=([0-9]+) held_ms=([0-9]+) rc=0\\n")),
         "missing, aborted or duplicate temperature record");
    auto peak = stoul(m[3]);
    need(peak >= 1000 && peak < 90000 && log.find("sample ms=") != string::npos, "invalid temperature");
    // The supervisor records every pause transition and every twentieth
    // reading. Check the summary against this independent part of the log.
    const auto samples = stoull(m[2]), pauses = stoull(m[4]), held = stoull(m[5]);
    const regex event("sample ms=([0-9]+) mc=([0-9]+) paused=([01]) abort=0");
    istringstream stream(log);
    string line;
    unsigned long long rows = 0, last = 0, stops = 0, since = 0, elapsed = 0;
    bool cooling = false, ended = false;
    while (getline(stream, line)) {
        if (line.compare(0, 12, "thermal_end ") == 0)
            ended = true;
        if (line.compare(0, 10, "sample ms=") != 0)
            continue;
        smatch e;
        need(!ended && regex_match(line, e, event), "invalid temperature sample");
        const auto ms = stoull(e[1]), mc = stoull(e[2]);
        need((!rows || ms > last) && mc >= 1000 && mc <= peak, "inconsistent temperature sample");
        const bool paused = e[3] == "1";
        if (paused && !cooling) {
            ++stops;
            since = ms;
        } else if (!paused && cooling) {
            elapsed += ms - since;
        }
        last = ms;
        cooling = paused;
        ++rows;
    }
    // Each printed timestamp and each individual held duration are rounded
    // down separately. The two totals can differ by up to 1 ms per pause.
    need(ended && rows && rows <= samples && (samples - 1) / 20 < rows &&
             !cooling && stops == pauses && held <= elapsed && elapsed - held <= stops,
         "inconsistent thermal summary");
    cout << "peak_mc=" << peak << " samples=" << m[2] << " pauses=" << m[4] << " held_ms=" << m[5] << '\n';
}

// A normal build has no probes. For a diagnostic capture, require a
// complete series of distinct and finite surfaces at each sampled present.
void checkSamples(const string &log) {
    if (log.find("inspect ") == string::npos) {
        cout << "intermediate_samples=disabled\n";
        return;
    }
    istringstream input(log);
    string line;
    set<pair<unsigned, unsigned>> samples;
    const set<unsigned> expected{20, 65, 218, 408, 608};
    const regex row("inspect ([0-9]+) ([0-9]+) [0-9]+ [0-9]+ nan=0 inf=0 zero=[0-9]+ neg=[0-9]+");
    smatch m;
    for (; getline(input, line);) {
        if (line.compare(0, 8, "inspect ") != 0)
            continue;
        need(regex_match(line, m, row), "invalid or nonfinite intermediate");
        unsigned present = stoul(m[1]), surface = stoul(m[2]);
        need(expected.count(present) && samples.emplace(present, surface).second,
             "unexpected or duplicate sample");
    }
    set<unsigned> surfaces;
    for (auto [frame, id] : samples)
        surfaces.insert(id);
    need(surfaces.size() == 30 && samples.size() == expected.size() * surfaces.size(),
         "incomplete intermediate captures");
    cout << "finite_intermediate_samples=" << samples.size() << '\n';
}

// Counter-free profiles are a separate evidence path. Require all five
// query passes, both build types and a complete set of GPU timestamps.
void checkProfile(const string &log, unsigned frames) {
    const regex total("profile samples=([0-9]+) skip=([0-9]+) missing=0 overflow=0 result=0");
    const regex pass(R"(profile type=(blas|tlas|query) id=([0-9]+) n=([0-9]+) sum_ms=([0-9.]+) mean_ms=([0-9.]+) p50_ms=([0-9.]+) p95_ms=([0-9.]+))");
    auto decimal = [](const string &value) {
        size_t used;
        double d = stod(value, &used);
        need(d > 0 && isfinite(d) && used == value.size(), "invalid GPU timing");
        return d;
    };
    istringstream stream(log);
    string line;
    smatch m;
    unsigned long long samples = 0, used = 0;
    set<pair<string,string>> groups;
    double queryMs = 0, buildMs = 0;
    while (getline(stream, line)) {
        if (line.rfind("profile samples=", 0) == 0) {
            need(!samples && regex_match(line, m, total), "incomplete timestamp summary");
            samples = stoull(m[1]);
            used = stoull(m[2]);
            need(samples && samples <= 16384 && used < samples, "invalid timestamp count");
        } else if (line.rfind("profile type=", 0) == 0) {
            need(samples && regex_match(line, m, pass), "invalid timestamp group");
            const string type = m[1], id = m[2];
            auto count = stoull(m[3]);
            need(groups.emplace(type, id).second && count <= samples && frames > 64 && count >= frames - 64 &&
                     (type == "query" || id == "0"), "duplicate or short timestamp group");
            used += count;
            double sum = decimal(m[4]), mean = decimal(m[5]);
            need(abs(sum - count * mean) <= .00006 + count * .0000051 &&
                     decimal(m[6]) <= decimal(m[7]), "inconsistent GPU timings");
            if (type == "query")
                queryMs += mean;
            else
                buildMs += mean;
        }
    }
    need(samples && used == samples && groups.size() == 7 && groups.count({"blas","0"}) &&
             groups.count({"tlas","0"}) && log.find("profile_error") == string::npos,
         "incomplete GPU timing");
    cout << "query_mean_sum_ms=" << queryMs << " build_mean_sum_ms=" << buildMs << '\n';
}

// Optional diagnostics must identify every sampled pipeline and account for
// every timestamp. Count startup swapchains too, even those never presented.
void checkTransport(const string &log, const string &mode, unsigned presents) {
    const bool detail = mode == "detail", shm = mode == "shm";
    need(detail || shm || mode == "copy", "unknown preview transport");
    const regex attach("preview_shm attached=1 size=([0-9]+) rgba=([01])");
    const regex window("preview_window w=([0-9]+) h=([0-9]+) depth=24 image=([0-9]+)x([0-9]+) format=([0-9]+)");
    const regex retired("preview_close frames=([0-9]+)");
    const regex close("preview_shm_closed frames=([0-9]+)");
    const regex count("profile samples=([0-9]+) .*");
    const regex query("profile type=query id=[0-9]+ n=([0-9]+) .*");
    const regex summary("detail dispatches=([0-9]+) frames=([0-9]+) stride=16 slots=([0-9]+) total_ms=([0-9.]+) mean_ms=([0-9.]+)");
    const regex pass("detail_pipeline id=([0-9]+) n=([0-9]+) sum_ms=([0-9.]+) per_frame_ms=([0-9.]+) p50_ms=([0-9.]+) p95_ms=([0-9.]+)");
    const regex copy("detail_copy frames=([0-9]+) mean_ms=([0-9.]+) p50_ms=([0-9.]+) p95_ms=([0-9.]+)");
    const regex create("detail_create id=([0-9]+) bytes=[1-9][0-9]*");
    const regex grid("detail_grid id=([0-9]+) first=[1-9][0-9]*x[1-9][0-9]*x[1-9][0-9]*");
    auto ms = [](const string &value) {
        size_t end;
        double v = stod(value,&end);
        need(end == value.size() && isfinite(v) && v > 0, "invalid diagnostic timestamp");
        return v;
    };
    unsigned long long size = 0, submitted = 0, slots = 0, dispatches = 0, frames = 0, used = 0;
    unsigned long long regular = 0, queries = 0, copied = 0;
    bool rgba = false, attached = false, matched = false;
    string retiredCount;
    double total = 0, sum = 0;
    set<string> created, grids, groups;
    smatch m;
    istringstream input(log);
    string line;
    while (getline(input,line)) {
        if (shm && regex_match(line,m,window)) {
            need(!size && !attached, "unclosed preview");
            size = 4ull * stoul(m[3]) * stoul(m[4]);
            matched = m[1] == m[3] && m[2] == m[4];
            rgba = m[5] == "37" || m[5] == "43";
        } else if (shm && regex_match(line,m,retired)) {
            // The provisional swapchain can differ from the drawable size.
            // It is eligible for retirement without SHM only before first use.
            if (matched) {
                need(attached && retiredCount.empty(), "bad shared image lifetime");
                retiredCount = m[1];
            } else {
                need(size && !attached && m[1] == "0", "frame on unmatched startup chain");
                size = 0;
            }
        } else if (line.rfind("preview_shm",0) == 0) {
            need(shm,"unexpected shared memory");
            if (regex_match(line,m,attach)) {
                need(matched && !attached && size && size == stoull(m[1]) && rgba == bool(stoul(m[2])),
                     "bad shared image");
                attached = true;
            } else {
                need(attached && regex_match(line,m,close) && m[1] == retiredCount,
                     "missing shared memory attachment");
                retiredCount.clear();
                submitted += stoull(m[1]);
                attached = false;
                size = 0;
            }
        } else if (regex_match(line,m,count)) {
            regular = stoull(m[1]);
        } else if (regex_match(line,m,query)) {
            queries = stoull(m[1]);
        } else if (line.rfind("detail",0) == 0) {
            need(detail, "unexpected detailed timings");
            if (regex_match(line,m,create)) {
                need(created.insert(m[1]).second, "duplicate compute identifier");
            } else if (regex_match(line,m,grid)) {
                need(created.count(m[1]) && grids.insert(m[1]).second, "invalid compute grid");
            } else if (regex_match(line,m,summary)) {
                need(!dispatches, "duplicate detail summary");
                dispatches = stoull(m[1]);
                frames = stoull(m[2]);
                slots = stoull(m[3]);
                total = ms(m[4]);
                need(regular && dispatches && slots <= 16384 && regular + dispatches == slots &&
                     frames && frames <= presents && abs(total - frames * ms(m[5])) < (1+frames)*.0000051,
                     "invalid timestamp accounting");
            } else if (regex_match(line,m,pass)) {
                const auto n = stoull(m[2]);
                double t = ms(m[3]);
                need(grids.count(m[1]) && groups.insert(m[1]).second && n && n <= dispatches &&
                     abs(t - frames * ms(m[4])) < (1+frames)*.0000051 && ms(m[5]) <= ms(m[6]),
                     "bad compute sample group");
                used += n;
                sum += t;
            } else {
                need(regex_match(line,m,copy) && !copied && ms(m[2]) > 0 && ms(m[3]) <= ms(m[4]),
                     "bad image copy timing");
                copied = stoull(m[1]);
            }
        }
    }
    if (shm)
        need(!attached && !size && submitted == presents && presents, "incomplete shared preview");
    if (detail)
        need(copied && copied == queries && dispatches && used == dispatches && groups == grids &&
             frames == (queries+15)/16 && abs(sum-total) < .0000051*(1+groups.size()),
             "incomplete compute timing");
}

void transportFixtures() {
    const string image = "preview_window w=640 h=360 depth=24 image=640x360 format=43\n"
                         "preview_shm attached=1 size=921600 rgba=1\n";
    const string startup = "preview_window w=640 h=360 depth=24 image=640x480 format=43\n";
    const string shared = startup + "preview_close frames=0\n" + image +
                          "preview_close frames=672\npreview_shm_closed frames=672\n";
    const string extras = "profile samples=4505 skip=479 missing=0 overflow=0 result=0\n"
                          "detail_create id=1 bytes=32\ndetail_grid id=1 first=10x6x1\n"
                          "detail dispatches=72 frames=36 stride=16 slots=4577 total_ms=18 mean_ms=0.5\n"
                          "detail_pipeline id=1 n=72 sum_ms=18 per_frame_ms=0.5 p50_ms=0.25 p95_ms=0.5\n"
                          "profile type=query id=0 n=575 sum_ms=9\n";
    const string timing = extras + "detail_copy frames=575 mean_ms=0.08 p50_ms=0.07 p95_ms=0.1\n";
    auto reject = [](const string &log, const string &mode) {
        try { checkTransport(log,mode,672); }
        catch (const runtime_error &) { return; }
        throw logic_error("accepted invalid preview diagnostics");
    };
    checkTransport(shared,"shm",672);
    checkTransport(timing,"detail",672);
    checkTransport("","copy",672);
    reject(shared,"copy");
    reject(timing,"copy");
    reject(shared + image,"shm");
    reject(startup + "preview_close frames=1\n" + shared,"shm");
    reject(string(shared).replace(shared.find("frames=672"),10,"frames=671"),"shm");
    reject(image + "preview_shm_closed frames=671\n","shm");
    reject(string(shared).replace(shared.find("921600"),6,"921601"),"shm");
    reject(string(shared).replace(shared.find("attached=1"),10,"attached=0"),"shm");
    reject(extras,"detail");
    reject(string(timing).replace(timing.find("4577"),4,"4576"),"detail");
    reject(string(timing).replace(timing.find("n=72"),4,"n=71"),"detail");
    reject(timing+shared,"detail");
}

// The controller records each 40-reading temperature window. The driver
// records changes to the delay actually used between presents.
void checkPacing(const string &log, const string &thermal, unsigned minimum, unsigned presents) {
    const bool ramp = thermal.find("pace_ramp ") != string::npos;
    command_pacing::Controller controller(ramp);
    need((log.find("pace_ramp ") != string::npos) == ramp, "mismatched ramp mode");
    if (ramp) {
        for (auto p : {&thermal, &log})
            need(p->find("pace_ramp initial_ms=200 ceiling_ms=250\n") != string::npos &&
                 p->find("pace_ramp ") == p->rfind("pace_ramp "), "ambiguous ramp settings");
    }
    istringstream run(thermal), layer(log);
    string line;
    smatch m;
    regex window("pace_window n=([0-9]+) peak_mc=([0-9]+) extra_ms=([0-9]+)");
    set<unsigned> allowed{minimum + controller.extra};
    need(regex_search(thermal, m, regex("thermal_end samples=[0-9]+ peak_mc=([0-9]+) pauses=([0-9]+) ")) &&
             stoul(m[1]) < 85000 && stoul(m[2]) <= 3, "unsafe adaptive run");
    int high = 0;
    while (getline(run, line)) {
        if (line.rfind("pace_window ", 0) != 0) continue;
        need(regex_match(line, m, window), "bad pacing window");
        int peak = stoi(m[2]);
        need(peak >= 1000 && peak < 90000, "bad pacing temperature");
        high = max(peak, high);
        for (int i = 0; i < 40; ++i) controller.update(peak);
        need(stoull(m[1]) == controller.windows && stoull(m[3]) == controller.extra,
             "pacing decision mismatch");
        allowed.insert(minimum + controller.extra);
    }
    need(controller.windows && regex_search(thermal, m, regex("thermal_end samples=([0-9]+) peak_mc=([0-9]+) ")) &&
             stoull(m[1]) / 40 == controller.windows && stoi(m[2]) >= high, "missing pacing windows");
    regex change("pace interval=([0-9]+) period_ms=([0-9]+)");
    regex end("pace_end intervals=([0-9]+) scheduled_ms=([0-9]+)");
    bool done = false;
    uint64_t elapsed = 0, at = 0, period = 0;
    while (getline(layer, line)) {
        if (line.rfind("pace ", 0) == 0) {
            need(!done && regex_match(line, m, change), "bad pacing change");
            auto now = stoull(m[1]), next = stoull(m[2]);
            need((period ? now > at : now == 0) && now < presents - 1 && next <= minimum + controller.ceiling() &&
                     allowed.count(unsigned(next)) && next != period, "invalid pacing interval");
            elapsed += period * (now - at);
            at = now;
            period = next;
        } else if (line.rfind("pace_end ", 0) == 0) {
            need(!done && period && regex_match(line, m, end) && stoull(m[1]) == presents - 1,
                 "invalid presentation count");
            elapsed += period * (presents - 1 - at);
            need(elapsed == stoull(m[2]), "inconsistent scheduled time");
            done = true;
        }
    }
    need(done && log.find("pacing_error") == string::npos, "incomplete adaptive pacing");
    cout << "pace_windows=" << controller.windows << " scheduled_ms=" << elapsed << '\n';
}

// Use one interval per presented path-traced frame, including any
// requested wait. Startup and console presents have no query dispatches.
void checkFrameCosts(const string &log, unsigned frames, unsigned presents) {
    const regex row("frame_cost n=([0-9]+) queries=([0-9]+) before_us=([0-9]+) gpu_wait_us=([0-9]+) desktop_us=([0-9]+) sleep_us=([0-9]+) target_ms=([0-9]+)");
    const regex pace("pace interval=([0-9]+) period_ms=([0-9]+)");
    istringstream input(log);
    string line;
    smatch m;
    need(presents>frames && presents<=4097, "invalid cost count");
    vector<unsigned> delays(presents);
    vector<uint64_t> wall, busy;
    uint64_t before=0, wait=0, desktop=0, sleep=0, total=0;
    size_t next=1, met=0, lastQuery=0;
    bool contiguous=true;
    while (getline(input,line)) {
        if (regex_match(line,m,pace)) {
            const auto change=stoull(m[1]);
            need(change<presents-1,"invalid delay index");
            fill(delays.begin()+change+1,delays.end(),stoul(m[2]));
        }
        if (line.rfind("frame_cost ",0)!=0) continue;
        need(regex_match(line,m,row) && next<presents && stoull(m[1])==next &&
             stoull(m[7])==delays[next] && delays[next]>0,"bad frame cost sequence");
        const auto n=stoull(m[2]), a=stoull(m[3]), b=stoull(m[4]), c=stoull(m[5]), d=stoull(m[6]);
        need((n==0 || n==5) && a<60000000 && b>0 && b<60000000 && c>0 && c<60000000 &&
             d<=60000000 && a+b+c+d+5>=1000ull*delays[next],"invalid frame costs");
        ++next;
        if (!n) continue;
        if(lastQuery && next!=lastQuery+1)contiguous=false;
        lastQuery=next;
        before+=a;wait+=b;desktop+=c;sleep+=d;total+=a+b+c+d;
        wall.push_back(a+b+c+d);
        busy.push_back(a+b+c);
        if (60*(a+b+c+d)<=1000000)++met;
    }
    need(next==presents && wall.size()==frames && frames>0,"missing frame costs");
    // Require genuine path-traced presentations for the rolling rate.
    // If the demo interleaves other presents, the wall-clock rate must
    // include them, so a rolling rate on this filtered list is invalid.
    uint64_t span = 0, best = UINT64_MAX;
    constexpr size_t window = 120;
    size_t first = 0;
    for (size_t i = 0; i < wall.size(); ++i) {
        span += wall[i];
        if (i >= window) span -= wall[i-window];
        if (i+1 >= window && span < best) {
            best = span;
            first = i+1-window;
        }
    }
    sort(busy.begin(),busy.end());
    sort(wall.begin(),wall.end());
    const double k=frames*1000.;
    cout<<"frame_costs="<<frames<<" before_ms="<<before/k<<" gpu_wait_ms="<<wait/k
        <<" desktop_ms="<<desktop/k<<" sleep_ms="<<sleep/k<<" period_ms_mean="<<total/k
        <<" work_ms="<<(total-sleep)/k<<" work_median_ms="<<busy[frames/2]/1000.
        <<" p95_ms="<<wall[(frames*95-1)/100]/1000.<<" met_60="<<met<<'\n';
    cout<<"min_work_ms="<<busy.front()/1000.<<" work_p95_ms="<<busy[(frames*95-1)/100]/1000.
        <<" min_interval_ms="<<wall.front()/1000.;
    if(contiguous && frames>=window)
        cout<<" best_120_start="<<first+1<<" best_120_fps="<<window*1e6/best;
    cout<<'\n';
}

// Exercise both the controller replay and the counting rules. In particular
// a presentation without path-tracing work must never raise the FPS count.
void checkMeterFixtures() {
    const string tag = "pace_ramp initial_ms=200 ceiling_ms=250\n";
    const string thermal = tag + "pace_window n=1 peak_mc=77000 extra_ms=220\n"
                                 "thermal_end samples=55 peak_mc=77000 pauses=0 held_ms=0 rc=0\n";
    const string intervals = tag + "pace interval=0 period_ms=216\npace interval=1 period_ms=236\n"
                                   "pace_end intervals=2 scheduled_ms=452\n";
    const string costs = "frame_cost n=1 queries=5 before_us=2000 gpu_wait_us=63000 desktop_us=1000 sleep_us=150000 target_ms=216\n"
                         "frame_cost n=2 queries=0 before_us=1000 gpu_wait_us=3000 desktop_us=2000 sleep_us=230000 target_ms=236\n";
    auto check = [&](const string &layer, const string &run) {
        checkPacing(layer,run,16,3);
        checkFrameCosts(layer,1,3);
    };
    check(intervals+costs,thermal);
    auto reject = [&](string layer, const string &run) {
        try { check(layer,run); }
        catch (const runtime_error &) { return; }
        throw logic_error("accepted invalid thermal or frame cost receipt");
    };
    reject(intervals+costs,thermal.substr(tag.size()));
    reject(intervals+costs,tag+thermal);
    reject(intervals+costs,thermal.substr(0,thermal.find("77000"))+"76000"+
           thermal.substr(thermal.find("77000")+5));
    reject(intervals,thermal);
    reject(intervals+costs+costs,thermal);
    for (auto key : {"n=2", "queries=0", "queries=5", "target_ms=216", "sleep_us=150000"}) {
        string corrupt = costs;
        corrupt.replace(corrupt.find(key),string(key).size(),string(key).substr(0,string(key).find('=')+1)+"1");
        reject(intervals+corrupt,thermal);
    }
}

// Windowed diagnostic runs also need the transfer records from the
// presenting layer and activity from the isolated Xwayland compositor client.
// Surface commits can be coalesced and decorations also cause commits.
void checkPreview(const fs::path &root, const string &log, unsigned presents) {
    need(log.find("offscreen_surface=0\n") != string::npos &&
         log.find("preview_window w=640 h=360 depth=24 image=640x360 ") != string::npos &&
         log.find("preview frames=1\n") != string::npos, "missing X11 output");
    smatch m;
    need(log.find("preview_total ") == log.rfind("preview_total ") && log.find("preview_error=") == string::npos &&
             regex_search(log, m, regex("preview_total frames=([0-9]+) matched=([0-9]+)\\n")) &&
             stoul(m[1]) == presents && stoul(m[2]) >= 631 && stoul(m[2]) <= presents, "incomplete window updates");
    const auto wayland = read(root / "wayland.log");
    const auto display = read(root / "display");
    need(regex_match(display, regex("[0-9]+\\n")) &&
         read(root / "device.log").find("Xwayland :" + display) == 0, "wrong preview display");
    const string transcript = "\n" + wayland;
    need(transcript.find("\ncommits=") == transcript.rfind("\ncommits=") &&
         regex_search(transcript, m, regex("\\ncommits=([0-9]+) attached=([0-9]+) callbacks=([0-9]+)\\n$")) &&
         stoul(m[1]) >= (presents + 1) / 2 && stoul(m[2]) >= (presents + 1) / 2 && stoul(m[3]) > 0,
         "missing Wayland frame traffic");
    auto before = read(root / "pre.throttle");
    need(regex_match(before, regex("[0-9]+\\n")) && before == read(root / "post.throttle"),
         "package throttling changed or unreadable");
    cout << "window_updates=" << presents << " wayland_commits=" << m[1] << " attached=" << m[2] << '\n';
}

// Require evidence of actual use. An enabled flag can still leave the
// ordinary walker selected, or the history selector frozen by another queue.
void checkScheduling(const string &log, const string &expected, unsigned modules,
                     unsigned frames, unsigned presents) {
    const bool history=expected=="history"||expected=="lane-history"||expected=="group-history"||expected=="nested-history";
    const bool vertical=expected=="vertical";
    const bool lane=expected=="lane"||expected=="lane-history"||vertical;
    const bool nested=expected=="nested"||expected=="nested-history";
    const bool pageGroups=expected=="page-group";
    const bool groups=expected=="group"||expected=="group-history"||nested||pageGroups;
    need(history||lane||groups||expected=="control","invalid scheduling expectation");
    istringstream lines(log);
    unsigned schedules=0,starts=0,rotations=0,producers=0,ends=0,pageFallbacks=0;
    string line;
    smatch state;
    const regex schedule(vertical ?
        R"(coherent_rays tile=2x4 (unit=(lane) )bytes=([0-9]+) output=([0-9]+))" :
        R"(coherent_rays tile=4x2 (unit=(lane|group|nested) )?bytes=([0-9]+) output=([0-9]+))");
    const regex result(R"(temporal_end frames=([0-9]+) sampled=128 accepted=([0-9]+) retries=([0-9]+) stored=([0-9]+))");
    while(getline(lines,line)){
        if(line=="group_fallback=descriptor_pages")++pageFallbacks;
        if(line.rfind("coherent_rays ",0)==0){
            need(regex_match(line,state,schedule)&&stoul(state[4])>stoul(state[3])&&
                 (nested?state[2]=="nested":groups?state[2]=="group":lane&&(!state[2].matched||state[2]=="lane")),
                 "unexpected ray permutation");
            ++schedules;
        }
        if(line.rfind("temporal_",0)!=0)continue;
        need(history,"unexpected history buffer");
        if(line.rfind("temporal_history slots=262144 banks=2 sample=128 ",0)==0)++starts;
        else if(line=="temporal_rotation=1")++rotations;
        else if(line=="temporal_producer=1")++producers;
        else if(regex_match(line,state,result)){
            need(stoul(state[1])>=frames && stoul(state[1])<=presents &&
                 stoul(state[2]) && stoul(state[4]),"no history coverage");
            ++ends;
        }else need(false,"frozen or unrecognized history state");
    }
    need(schedules==((lane||groups)?modules:0u),"incomplete scheduling coverage");
    if(pageGroups)need(pageFallbacks==modules,"missing page scheduling fallback");
    if(history)need(starts==1&&rotations==1&&producers==1&&ends==1,"incomplete history receipts");
}

// One sample per 251 ray starts. The histogram counts lanes, so each
// observed k-lane group contributes k entries. Inverse-weight to estimate
// active lanes per box visit rather than over-representing wider groups.
void checkNodeWork(const string &log, uint64_t rays, bool prune) {
    const regex summary("node_sample stride=251 rays=([0-9]+) pruned=([0-9]+)");
    const regex row("node_lanes active=([0-9]+) visits=([0-9]+)");
    istringstream input(log);
    string line;
    smatch m;
    uint64_t sampled=0, skipped=0, visits=0;
    double groups=0;
    set<unsigned> widths;
    while(getline(input,line)){
        if(line.rfind("node_",0)!=0)continue;
        if(regex_match(line,m,summary)){
            need(!sampled && rays && rays<=UINT32_MAX && stoull(m[1])==(rays+250)/251,
                 "missing or duplicate traversal sample");
            sampled=stoull(m[1]);
            skipped=stoull(m[2]);
            need((skipped!=0)==prune,"unexpected deferred-branch pruning");
        }else{
            need(sampled && regex_match(line,m,row),"invalid lane histogram");
            const auto active=stoull(m[1]), n=stoull(m[2]);
            need(active>0 && active<=128 && widths.insert(active).second && n && n<UINT32_MAX,
                 "invalid active lanes or visits");
            visits+=n;
            groups+=double(n)/active;
        }
    }
    need(sampled && visits && skipped<=visits,"empty or inconsistent traversal sample");
    cout<<"sampled_rays="<<sampled<<" node_visits="<<visits<<" pruned="<<skipped
        <<" nodes_per_ray="<<double(visits)/sampled<<" active_lanes="<<visits/groups
        <<" groups_per_ray="<<groups/sampled<<'\n';
}

void nodeFixtures(){
    const string a="node_sample stride=251 rays=2 pruned=0\n";
    const string b="node_lanes active=8 visits=16\nnode_lanes active=4 visits=4\n";
    checkNodeWork(a+b,252,false);
    checkNodeWork("node_sample stride=251 rays=2 pruned=1\n"+b,502,true);
    auto reject=[](const string &log,uint64_t rays,bool prune){
        try { checkNodeWork(log,rays,prune); }
        catch(const runtime_error &) { return; }
        throw logic_error("accepted bad traversal sample");
    };
    reject(a+b,251,false);
    reject(a+b,252,true);
    reject(a+a+b,252,false);
    reject(a+b+b,252,false);
    reject(a,252,false);
    reject(a+b+"node_lanes active=0 visits=1\n",252,false);
    reject(a+b+"node_lanes active=129 visits=12\n",252,false);
}

int main(int argc, char **argv) try {
    string expected, transport, nodeMode;
    if(argc==8 && string(argv[3])=="--preview"){
        nodeMode=argv[7];
        need(nodeMode=="visits"||nodeMode=="prune","unknown traversal diagnostic");
        --argc;
    }
    if(argc==7 && (string(argv[3])=="--preview-profile"||!nodeMode.empty())){
        transport=argv[6];
        need(!transport.empty(),"empty transport expectation");
        --argc;
    }
    if(argc==6 && (string(argv[3])=="--preview-profile"||!nodeMode.empty())){
        expected=argv[5];
        need(!expected.empty(),"empty scheduling expectation");
        --argc;
    }
    if (argc == 2 && string(argv[1]) == "--self-test") {
        checkMeterFixtures();
        transportFixtures();
        nodeFixtures();
        checkScheduling("coherent_rays tile=2x4 unit=lane bytes=512 output=720\n","vertical",1,631,672);
        const string group="coherent_rays tile=4x2 unit=group bytes=512 output=720\n";
        const string nested="coherent_rays tile=4x2 unit=nested bytes=512 output=720\n";
        checkScheduling(nested,"nested",1,631,672);
        const string fallback="group_fallback=descriptor_pages\n";
        checkScheduling(fallback+group,"page-group",1,631,672);
        const string start="temporal_history slots=262144 banks=2 sample=128 direction_bits=9\n"
                           "temporal_producer=1\ntemporal_rotation=1\n";
        const string end="temporal_end frames=631 sampled=128 accepted=100 retries=20 stored=127\n";
        checkScheduling(group+start+end,"group-history",1,631,672);
        checkScheduling("","control",1,631,672);
        auto reject=[](const string &log,const string &mode){
            try { checkScheduling(log,mode,1,631,672); }
            catch(const runtime_error &) { return; }
            throw runtime_error("accepted false scheduling evidence");
        };
        reject(start+end,"group-history");
        reject(group,"lane");
        reject(group,"vertical");
        reject(group,"nested");
        reject(group,"page-group");
        reject(fallback+nested,"page-group");
        reject(fallback+fallback+group,"page-group");
        reject(nested,"lane");
        reject(nested,"group");
        reject("coherent_rays tile=2x4 unit=lane bytes=512 output=720\n","lane");
        reject(group+group,"group");
        reject(group+start+end+"temporal_frozen queues=multiple\n","group-history");
        reject(start+"temporal_end frames=631 sampled=128 accepted=0 retries=20 stored=127\n","history");
        reject("","history");
        return 0;
    }
    const string mode = argc > 3 ? argv[3] : "";
    const bool preview = mode == "--preview" || mode == "--preview-profile";
    const bool timed = mode == "--profile" || mode == "--preview-profile";
    const bool adaptive = mode == "--adaptive" || preview;
    bool lighting = (argc == 4 || argc == 5) && (mode == "--lighting" || timed || adaptive);
    need(argc == 3 || lighting || (argc == 4 && string(argv[3]) == "--guarded"),
         "check-direct-vulkan run-directory expected-PCI-ID [--guarded | (--lighting | --profile | --adaptive | --preview | --preview-profile) [period-ms [expected-schedule [copy|shm|detail]]]]");
    string period = argc == 5 ? argv[4] : "200";
    need(regex_match(period, regex("[1-9][0-9]{0,2}|1000")), "invalid frame period");
    fs::path root(argv[1]), base = root / "quake2rtx/baseq2";
    need(read(root / "rc") == "0\n", "unclean exit");
    if (argc >= 4)
        checkTemperature(read(root / "run.log"));
    auto log = read(root / "layer.log"), console = read(base / "logs/console.log");
    auto has = [&](string s) { return log.find(s) != string::npos; };
    need(has(" pci=" + string(argv[2]) + "\n") && !has("llvmpipe") && !has("relay") &&
             !fs::exists(root / "worker.log"),
         "not direct GPU execution");
    need(has("first_compute_build=1") && !has("submit_error=") && !has("page_submit_blocked="),
         "build or submission failed");
    need(has("device_build=compute") && has(timed ? "create_device=0 adapter=compute proof=0\n" : "create_device=0 adapter=compute proof=1\n") &&
             has("first_query_grid="),
         "compute path");
    smatch m;
    need(regex_search(log, m, regex("device=([^\\n]+) pci=")) &&
             console.find("Picked physical device 0: " + m[1].str()) != string::npos,
         "selected device mismatch");
    need(console.find("Using VK_KHR_ray_query") != string::npos, "missing ray queries");
    need(has("upload_complete ") && has("page_translation=1 ") && has("page_close ") &&
             regex_search(log, regex("page_close tables=[1-9][0-9]* pages=[1-9][0-9]* error=0\\n")) &&
             !has("page_error="),
         "texture translation failed");
    uint64_t rays = 0, commits = 0;
    if (timed) {
        need(!has("gpu rays=") && !has("gpu presents=") && !has("proof=1") && !has("node_sample ") &&
             !has("node_lanes "), "mixed timing mode");
    } else {
        need(regex_search(log, m, regex("gpu rays=([0-9]+) commits=([0-9]+)")), "missing device counters");
        rays = stoull(m[1]);
        commits = stoull(m[2]);
        need(rays > 0 && commits > 0, "empty counters");
        if(!nodeMode.empty())checkNodeWork(log,rays,nodeMode=="prune");
    }
    need(regex_search(log, m,
                      regex("summary modules=([0-9]+) builds=([0-9]+) tlas=([0-9]+) dispatches=([0-9]+) "
                            "vendor=0 submits=([0-9]+) presents=([0-9]+) errors=0\\n")),
         "bad layer summary");
    unsigned frames = stoul(m[3]) / 2;
    need(stoul(m[1]) >= 4 && frames >= 2 && stoul(m[3]) == frames * 2 && stoul(m[2]) > frames * 2 &&
             stoul(m[4]) == frames * 5 && stoul(m[5]) > frames && stoul(m[6]) >= frames,
         "incomplete path-traced frames");
    const auto presents = stoul(m[6]);
    if(!expected.empty()){
        checkScheduling(log,expected,stoul(m[1]),frames,presents);
        cout<<"verified_schedule="<<expected<<'\n';
    }
    if (preview)
        checkPreview(root, log, presents);
    else if (lighting)
        need(!has("preview_window "), "unexpected window preview");
    if (timed || has("profile period_ns="))
        checkProfile(log, frames);
    if(!transport.empty()) {
        checkTransport(log,transport,presents);
        cout << "verified_transport=" << transport << '\n';
    }
    if (adaptive)
        checkPacing(log, read(root / "run.log"), stoul(period), presents);
    else if (lighting)
        need(!has("pace_end ") && !has("pace interval="), "unexpected adaptive mode");
    if (preview && (has("frame_cost ") || has("pace_ramp ")))
        checkFrameCosts(log, frames, presents);
    auto cfg = read(base / "q2config.cfg");
    for (auto token : {"pt_caustics \"1\"", "drs_enable \"0\"", "pt_num_bounce_rays \"1\"",
                       "ray_tracing_api \"query\"", "vid_vsync \"0\""})
        need(cfg.find(string("seta ") + token + "\n") != string::npos, "renderer settings");
    need(console.find("] " + to_string(frames) + " frames, ") != string::npos,
         "frame count differs from GPU counters");
    cout << "device=" << argv[2] << " frames=" << frames;
    if (timed) cout << " counters=disabled\n";
    else cout << " rays=" << rays << " commits=" << commits << '\n';
    if (lighting) {
        need(cfg.find("seta vid_geometry \"640x360\"\n") != string::npos &&
                 cfg.find("seta viewsize \"50\"\n") != string::npos, "resolution mismatch");
        need(frames == 631 && has("first_query_grid=20x23x2") && has("\nframe_period_ms=" + period + "\n") &&
                 has("widen_storage 640 360\n") && has("initialized_color_ranges="),
             "wrong render profile");
        need(regex_search(log, m, regex("subgroup_width=([1-9][0-9]*)\\n")) &&
                 has("full_subgroup_pipeline=" + m[1].str() + "\n"),
             "missing full subgroup pipeline");
        need(log.find("frame_period_ms=") == log.rfind("frame_period_ms="), "ambiguous frame period");
        // The console prints elapsed seconds to two decimal places. A timed
        // sequence of N frames contains at least N-1 presentation intervals.
        need(regex_search(console, m, regex(R"(\] 631 frames, ([0-9]+\.[0-9]{2}) seconds: ([0-9]+\.[0-9]+) fps)")),
             "missing timedemo result");
        double seconds = stod(m[1]), fps = stod(m[2]);
        need(seconds > 0 && fps > 0 && abs(frames / fps - seconds) <= 0.006,
             "inconsistent timedemo result");
        need(seconds + 0.006 >= (frames - 1) * stoi(period) / 1000., "exceeded requested pacing");
        cout << "period_ms=" << period << " elapsed_s=" << seconds << " fps=" << fps << '\n';
        checkSamples(log);
    }
    bool visible = true;
    size_t pictures = 0;
    for (const auto &file : fs::directory_iterator(base / "screenshots")) {
        if (file.path().extension() != ".png")
            continue;
        ++pictures;
        png_image im{};
        im.version = PNG_IMAGE_VERSION;
        need(png_image_begin_read_from_file(&im, file.path().c_str()), "missing image");
        need(im.width >= 320 && im.width <= 4096 && im.height >= 180 && im.height <= 4096,
             "image dimensions");
        if (lighting)
            need(im.width == 640 && im.height == 360, "output dimensions");
        im.format = PNG_FORMAT_RGB;
        vector<unsigned char> rgb(PNG_IMAGE_SIZE(im));
        need(png_image_finish_read(&im, nullptr, rgb.data(), 0, nullptr), "invalid image");
        double x = 0, x2 = 0;
        size_t mid = 0, n = 0;
        for (unsigned j = im.height / 5; j < 4 * im.height / 5; j++)
            for (unsigned i = im.width / 5; i < 4 * im.width / 5; i++) {
                auto p = &rgb[(i + j * im.width) * 3];
                double y = (p[0] + 2. * p[1] + p[2]) / 4;
                x += y;
                x2 += y * y;
                mid += y > 5 && y < 250;
                n++;
            }
        double sigma = sqrt(max(0., x2 / n - (x / n) * (x / n)));
        cout << file.path().filename() << " dimensions=" << im.width << "x" << im.height << " mean=" << x / n
             << " center_sigma=" << sigma << " mid=" << double(mid) / n
             << " largest_black=" << largestBlack(rgb, im.width, im.height) << "\n";
        visible &= sigma > 3 && mid > n / 10;
    }
    need(pictures > 0 && fs::exists(base / "screenshots/quake000.png"), "missing screenshots");
    if (lighting) {
        need(pictures == 5, "expected five screenshots");
        for (int i = 0; i < 5; i++)
            need(fs::is_regular_file(base / "screenshots" / ("quake00" + to_string(i) + ".png")),
                 "missing capture");
    }
    need(visible, "blank or clipped image");
    return 0;
} catch (exception &e) {
    cerr << e.what() << "\n";
    return 1;
}
