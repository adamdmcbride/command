// SPDX-License-Identifier: MIT
#include "preview_phase.h"

int main() {
    command_pacing::PreviewPhase p;
    const int64_t start = 2'000'000'000LL;
    // Wakeup jitter must not accumulate, including noninteger periods.
    auto now = start;
    for (int i = 0; i <= 3600; ++i) {
        auto wake = p.deadline(now, 60);
        if (wake != start + i * 1000000000LL / 60) return 1;
        now = wake + (i % 7) * 170000;
        p.posted(now);
        now += 6000000;
    }
    now += 22000000;
    if (p.deadline(now,60) != now) return 2;
    p.posted(now);
    if (p.deadline(now+10000,60) < now + 12499999) return 3;
    now += 3000000000;
    if (p.deadline(now,60) != now) return 4;
    p.posted(now);
    if (p.deadline(now+1,30) != now+1) return 5;
    if (p.deadline(now+2,0) != now+2 || p.rate) return 6;
    if (p.deadline(now+3,1001) != now+3 || p.rate) return 7;
    // Vary render time and cooling independently. Every submitted frame
    // must respect the requested minimum even after a late wakeup.
    now = start;
    p.deadline(now, 60, 1);
    p.posted(now);
    for (int i = 0; i < 1200; ++i) {
        const unsigned ms = 17 + (i % 24);
        const auto ready = now + (i % 15) * 1000000LL;
        const auto wake = p.deadline(ready, 60, ms);
        if (wake != now + ms * 1000000LL) return 8;
        now = wake + (i % 5) * 60000;
        p.posted(now);
    }
    auto cool = p.deadline(now+1000, 60, 1);
    if (cool < now+16000000 || cool > now+16666667) return 9;
    p.posted(cool);
    if (p.deadline(cool+80000000, 60, 40) != cool+80000000) return 10;
    p.posted(cool+80000000);
    if (p.deadline(cool+81000000, 60, 1000) != cool+1080000000) return 11;
    command_pacing::PreviewPhase q;
    if (q.beforeFence(start, 60, 20) != start) return 12;
    q.deadline(start, 60);
    q.posted(start);
    if (q.beforeFence(start+1, 60, 1) != start+16666666) return 13;
    if (q.beforeFence(start+2, 60, 28) != start+28000000) return 14;
    if (q.beforeFence(start+3, 30, 28) != start+3 ||
        q.beforeFence(start-1, 60, 28) != start-1) return 15;
    if (q.last != start || q.next != start+16666666 || q.rate != 60 || q.fraction != 40) return 16;
    // Extra cooling requested while asleep must delay the eventual put.
    if (q.deadline(start+28000000, 60, 33) != start+33000000) return 17;
    q.posted(start+33000000);
    if (q.beforeFence(start+64000000, 60, 1) != start+64000000) return 18;
    command_pacing::NativePhase native;
    if (native.releaseAt(start, 60, 1, 0)) return 19;
    if (native.releaseAt(start+5000000, 60, 25, start) != start+25000000) return 20;
    if (native.releaseAt(start+61000000, 60, 25, start+25000000) != start+61000000) return 21;
    if (native.releaseAt(start+62000000, 0, 25, start+61000000) || native.phase.last) return 22;
    if (native.releaseAt(start, 60, 1, start+1) || native.releaseAt(start, 1001, 1, start-1)) return 23;
    if (native.releaseAt(start+1, 60, 1000, start) != start+1000000000) return 24;
    // Native presentation sometimes returns immediately and sometimes
    // waits a full refresh. Neither case should add a second refresh.
    native = {};
    now = start;
    for (int i = 1; i <= 3600; ++i) {
        const auto returned = now + (i % 2 ? 2000000 : 16666666);
        now = native.releaseAt(returned, 60, 1, now);
        if (now != start + int64_t(i) * 1000000000 / 60) return 25;
    }
    if (native.releaseAt(now+1, 30, 1, now) != now+33333333) return 26;
    now += 33333333;
    if (native.releaseAt(now+1, 30, 41, now) != now+41000000) return 27;
    return 0;
}
