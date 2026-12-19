// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include <stdint.h>

namespace xegfx {
constexpr uint64_t clockHz=268500000, pixels=2720*1646;
constexpr uint64_t periodNS=(pixels*1000000000ULL+clockHz/2)/clockHz;
constexpr uint64_t refreshMilliHz=(clockHz*1000+pixels/2)/pixels;
struct Hardware {
    uint32_t vendor, device;
    uint64_t ticksNs;
    bool builtIn;
};
constexpr bool matches(Hardware h) {
    return h.vendor==0x8086 && h.device==0x0a2e && h.builtIn &&
           h.ticksNs==periodNS;
}
// Round to absolute deadlines from the origin. Skip missed frames and do
// not accumulate integer round-off. Call reset on mode change or resume.
struct Clock {
    uint64_t origin=0, last=0, target=0;
    bool active=false;
    void reset(){active=false;target=0;}
    // One permit per submitted frame. Once a full refresh interval has
    // elapsed, allow the next frame now instead of sleeping a second time.
    // Restart the phase when late. Never issue catch-up permits.
    uint64_t frameStart(uint64_t now) {
        if(active && now>=last && target && now>=target && now-target>periodNS){
            origin=last=target=now;
            return now;
        }
        target=deadline(now);
        return target;
    }
    uint64_t deadline(uint64_t now) {
        if(!active || now<last || now-last>1000000000ULL ||
           now-origin>=3600000000000ULL) { origin=now;active=true; }
        last=now;
        uint64_t elapsed=now-origin;
        // Ratio reduced by 500,000. Absolute deadline always rounds up.
        constexpr uint64_t n=pixels*2000ULL, d=clockHz/500000;
        static_assert(n*clockHz==d*pixels*1000000000ULL,"period ratio");
        const uint64_t index=elapsed*d/n+1;
        const uint64_t offset=(index*n+d-1)/d;
        if(origin>UINT64_MAX-offset){ reset();return 0; }
        return origin+offset;
    }
};
}
