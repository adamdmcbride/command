// SPDX-License-Identifier: MIT
#include "present_timeline.h"
#include <cstdio>
#include <string>
#include <vector>

struct Clock {
    static inline int64_t ns = 0;
    static auto now() {
        return std::chrono::time_point<Clock, std::chrono::nanoseconds>(std::chrono::nanoseconds(ns));
    }
};

int main() {
    PresentTimeline<int, Clock, 3> trace, mixed, batch;
    std::vector<std::string> log;
    auto emit = [&](const char *fmt, auto... args) {
        char line[150];
        std::snprintf(line, sizeof(line), fmt, args...);
        log.emplace_back(line);
    };
    const int ids[]{3,4};
    trace.present(1, ids+1);
    Clock::ns += 1000000000;
    trace.query();
    trace.present(1, ids);
    Clock::ns += 16666666;
    trace.query();
    trace.query();
    trace.present(1, ids);
    Clock::ns += 27000001;
    trace.present(1, ids);
    trace.finish(emit);
    if (log != std::vector<std::string>{"timeline presents=3 mixed=0 overflow=0",
            "present_interval n=1 ns=16666666 recorded=2",
            "present_interval n=2 ns=27000001 recorded=0"}) return 1;
    log.clear();
    trace.present(1, ids);
    trace.finish(emit);
    mixed.query();
    mixed.present(1, ids);
    mixed.present(1, ids+1);
    mixed.finish(emit);
    batch.query();
    batch.present(2, ids);
    batch.finish(emit);
    return log != std::vector<std::string>{"timeline presents=3 mixed=0 overflow=1",
        "timeline presents=1 mixed=1 overflow=0", "timeline presents=0 mixed=1 overflow=0"};
}
