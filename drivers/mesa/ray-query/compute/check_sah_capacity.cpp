// SPDX-License-Identifier: MIT
#include "sah_capacity.h"
#include "leaf_shortcut.h"
#include <cstdint>
#include <cstdio>

int main() {
    using command_order::traceCapacity;
    using command_order::leafShortcut;
    static_assert(leafShortcut(512,UINT32_MAX,512));
    static_assert(leafShortcut(515,515,UINT32_MAX));
    static_assert(!leafShortcut(512,512,512));
    static_assert(!leafShortcut(512,516,UINT32_MAX));
    static_assert(!leafShortcut(513,513,UINT32_MAX));
    static_assert(!leafShortcut(514,514,UINT32_MAX));
    static_assert(!leafShortcut(UINT32_MAX,UINT32_MAX,UINT32_MAX));
    using command_order::orderedShortcut;
    static_assert(!orderedShortcut(513,513,577));
    static_assert(!orderedShortcut(513,577,UINT32_MAX));
    static_assert(!orderedShortcut(517,517,UINT32_MAX));
    static_assert(!orderedShortcut(1,UINT32_MAX,1));
#ifdef COMMAND_UNARY_JUMP
    static_assert(orderedShortcut(513,513,UINT32_MAX));
    static_assert(orderedShortcut(513,UINT32_MAX,513));
#else
    static_assert(!orderedShortcut(513,513,UINT32_MAX));
#endif
    static_assert(traceCapacity(4095,4096,2)==4096);
    static_assert(traceCapacity(4096,4096,1)==8192);
    static_assert(traceCapacity(21188,32768,2)==131072);
    static_assert(traceCapacity(300000,524288,2)==1048576);
    static_assert(traceCapacity(1048577,2097152,2)==2097152);
    for (unsigned levels=0; levels<=2; ++levels) {
        uint32_t base=2, prior=0;
        for (uint32_t n=0; n<=(1u<<23); ++n) {
            if (n>base) base*=2;
            auto cap=traceCapacity(n,base,levels);
            if (cap<prior || cap<base || (cap&(cap-1)) || cap>(base<<levels) ||
                (base>=1048576 && cap!=base)) return 1;
            prior=cap;
        }
    }
    std::puts("SAH capacity monotone for every primitive count and level");
}
