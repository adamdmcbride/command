// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <cstdlib>
#include <cstdint>
#ifdef __linux__
#include <unistd.h>
#endif

namespace command_pacing {
// An opt-in supplement to the caller's minimum frame interval. Decisions
// use the hottest of 40 consecutive 50 ms readings, including short spikes
// that may have passed by the time the frame is presented.
struct Controller {
    static constexpr unsigned limit = 90;
    static constexpr unsigned rampLimit = 250;
    bool ramp;
    // Start 70 ms above the floor, leaving time for thermal soak.
    unsigned extra;
    explicit Controller(bool rampUp = false) : ramp(rampUp), extra(rampUp ? 200u : 70u) {}
    unsigned ceiling() const { return ramp ? rampLimit : limit; }
    int high = 0;
    unsigned samples = 0;
    unsigned windows = 0;
    // A graph that already owns the frame target needs no second limiter
    // while cool. Use the existing delay channel only to relieve pressure.
    unsigned targetMs = 0;
    unsigned warmSamples = 0;
    void follow(unsigned intervalMs) {
        targetMs = intervalMs;
        extra = 0;
    }
    bool update(int mc) {
        high = std::max(high, mc);
        if (targetMs) {
            // Respond to a sudden spike on the next 50 ms sample. Wait a
            // second before lowering the rate again at the same temperature.
            ++samples;
            warmSamples += mc >= 76000;
            const bool urgent = (mc >= 80000 && extra < targetMs+10) ||
                                (mc >= 79000 && extra < targetMs+5) ||
                                (mc >= 78000 && extra < targetMs+2);
            if (!urgent && samples < 20) return false;
            ++windows;
            if (high >= 78000 || warmSamples * 2 >= samples) {
                unsigned step = high>=80000 ? 10 : high>=79000 ? 5 : high>=78000 ? 2 : 1;
                extra = std::min(ceiling(),std::max(targetMs,extra)+step);
            } else if (extra && high <= 76000 && warmSamples * 4 < samples) {
                extra = extra <= targetMs+1 ? 0 : extra-1;
            }
            high = 0;
            warmSamples = samples = 0;
            return true;
        }
        if (++samples != 40)
            return false;
        ++windows;
        if (ramp) {
            // Start cool, then approach the requested floor in bounded steps.
            // Keep a quiet band below the 81 C pause threshold. A hot window
            // reverses multiple cool steps even if the next reading is low.
            if (high >= 79000)
                extra += 50;
            else if (high >= 77000)
                extra += 20;
            else if (high >= 76000)
                extra += 5;
            else if (windows > 4 && high < 74000)
                extra -= std::min(extra, high < 71000 ? 12u : 5u);
        } else if (high >= 80000)
            extra += 20;
        else if (high >= 79000)
            extra += 10;
        else if (high >= 78000)
            extra += 5;
        else if (windows > 4 && high < 77000)
            extra -= std::min(extra, high < 76000 ? 5u : 2u);
        extra = std::min(extra, ceiling());
        high = 0;
        samples = 0;
        return true;
    }
};
#ifdef __linux__
// One anonymous file per supervised launch. The layer reads a single word
// at presentation. The hard temperature and power checks stay in the parent.
static constexpr uint32_t tag = 0x43515000;
// Reject a mismatched supervisor before accepting any delay from it.
inline uint32_t feedbackTag(bool ramp) { return ramp ? tag + 0x100u : tag; }
inline bool publish(int fd, unsigned extra, bool ramp = false) {
    const uint32_t value = feedbackTag(ramp) | extra;
    return extra <= (ramp ? Controller::rampLimit : Controller::limit) &&
           pwrite(fd, &value, sizeof(value), 0) == sizeof(value);
}
inline int descriptor() {
    const char *s = std::getenv("COMMAND_QUERY_PACING_FD");
    if (!s || !*s)
        return -1;
    char *end = nullptr;
    long n = std::strtol(s, &end, 10);
    return *end || n < 3 || n > INT32_MAX ? -1 : int(n);
}
inline bool readDelay(int fd, unsigned &extra, bool ramp = false) {
    uint32_t word;
    const uint32_t base = feedbackTag(ramp);
    if (fd < 3 || pread(fd, &word, sizeof(word), 0) != sizeof(word) ||
        word < base || word > base + (ramp ? Controller::rampLimit : Controller::limit))
        return false;
    extra = word - base;
    return true;
}
#endif
}
