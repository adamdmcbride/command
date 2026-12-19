// SPDX-License-Identifier: BSD-2-Clause
#include "timing.hpp"
#include <cstdio>
#include <cassert>
using namespace xegfx;
int main(){
    static_assert(periodNS==16674562 && refreshMilliHz==59972);
    static_assert(matches({0x8086,0x0a2e,16674562,true}));
    static_assert(!matches({0x8086,0x0a2e,16674562,false}));
    static_assert(!matches({0x8086,0x0a2e,16666667,true}));
    static_assert(!matches({0x8086,0x0a2e,0,true}));
    static_assert(!matches({0x8086,0x0a2f,16674562,true}));
    static_assert(!matches({0x1002,0x0a2e,16674562,true}));
    Clock c;
    const uint64_t base=123456789;
    uint64_t t=base;
    for(uint64_t i=1;i<=200000;i++){
        t=c.deadline(t);
        __uint128_t target=(__uint128_t)i*pixels*1000000000ULL;
        __uint128_t got=(__uint128_t)(t-base)*clockHz;
        assert(got>=target && got-target<clockHz);
    }
    t+=periodNS*5+44;
    auto next=c.deadline(t);
    assert(next>t && next-t<=periodNS+1 && c.deadline(t)==next);
    assert(c.deadline(1)==periodNS+2);
    assert(c.deadline(5000000000ULL)==5000000000ULL+periodNS+1);
    c.reset();assert(c.deadline(200)==200+periodNS+1);
    assert(!c.deadline(UINT64_MAX));
    assert(c.deadline(0)==periodNS+1);
    Clock permit;
    uint64_t prior=permit.frameStart(base);
    assert(prior==base+periodNS+1);
    for(unsigned i=0;i<80000;i++){
        const uint64_t render=i%2?18000000ULL:4000000ULL;
        const auto next=permit.frameStart(prior+render);
        if(render>periodNS)assert(next==prior+render);
        assert(next-prior>=periodNS && next-prior<=18000000ULL);
        prior=next;
    }
    uint64_t slow=prior+68000000;
    assert(permit.frameStart(slow)==slow);
    assert(permit.frameStart(slow)==slow+periodNS+1);
    permit.reset();
    assert(permit.frameStart(9)==9+periodNS+1);
    assert(permit.frameStart(4)==4+periodNS+1);
    puts("PASS 80000 alternating render times, missed period, stall, no bursts");
    puts("PASS hardware filters, 200000 absolute deadlines, stalls, restart, wraparound");
}
