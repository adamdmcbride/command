// SPDX-License-Identifier: MIT
#pragma once
#include <cstddef>
// The native Mesa builder and the explicit Vulkan layer use the same
// push constants, barrier boundaries, and workgroup counts.
namespace command_order {
struct Pass {
    VkDeviceAddress base;
    uint32_t count,capacity,span,step,level;
    uint32_t header; // 0 = existing, 1 = packed sizes, 2 = device address
    uint32_t kind; // BLAS leaf tag, TRI = 0 and AABB = 3
};
static_assert(offsetof(Pass,kind)==32);

template<class Run>
inline void schedule(Pass &pass, VkBuildAccelerationStructureFlagsKHR flags, Run run) {
    // The first centroid pass completely orders the root by (key, index).
    // Only the cheaper build mode needs the Morton permutation.
    if(!(flags&VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR)||pass.capacity<8) {
        // Morton normalization needs only the root bounds. Reduce the leaves
        // directly, with at most 128 partials in the unused key scratch.
        pass.level=pass.capacity+2;
        if(pass.capacity>1024){
            pass.span=pass.capacity/128<128?pass.capacity/128:128;
            run(128*pass.span);
            pass.step=pass.span;
            pass.span=0;
        }
        run(128);
        pass.level=pass.step=0;
        run(pass.capacity);
        pass.span=256;
        run(pass.capacity/2);
        for(pass.span=512;pass.span<=pass.capacity;pass.span*=2) {
            for(pass.step=pass.span/2;pass.step>=256;pass.step/=2)run(pass.capacity/2);
            pass.step=0;
            run(pass.capacity/2);
        }
    } else {
        // Bound the grid by the portable 65535 workgroups per axis.
        for(uint32_t block=pass.capacity;block>=8&&pass.capacity/block<=65535;block/=2) {
            pass.span=block;pass.level=pass.capacity+1;
            run(128*(pass.capacity/block));
            // Finish each independent segment in ascending order. A whole tile
            // and the final eight merge steps of larger spans fit in shared memory.
            pass.level=pass.capacity;
            pass.step=block<256?block:256;
            pass.span=block<=256?pass.capacity:256;
            run(pass.capacity/2);
            for(uint32_t width=512;width<=block;width*=2) {
                pass.span=width==block?pass.capacity:width;
                pass.level=0;
                for(pass.step=width/2;pass.step>=256;pass.step/=2)run(pass.capacity/2);
                pass.level=pass.capacity;
                pass.step=0;
                run(pass.capacity/2);
            }
            pass.step=0;
        }
        pass.level=pass.capacity+3;
        run(pass.capacity/4);
    }
    // Once all parents fit in one workgroup, the shader finishes the
    // remaining reductions in shared memory without another dispatch.
    for(pass.level=pass.capacity/2;pass.level;pass.level/=2) {
        run(pass.level);
        if(pass.level<=128)break;
    }
}
}
