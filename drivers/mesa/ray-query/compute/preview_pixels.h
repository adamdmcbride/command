// SPDX-License-Identifier: MIT
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace preview_pixels {
// Source and destination are non-overlapping, aligned 32-bit buffers.
// Copy and reorder in one pass. Never modify the mapped GPU buffer.
inline void copy(uint32_t *dst, const uint32_t *src, size_t count, bool rgba) {
    if (!rgba) {
        std::memcpy(dst,src,count*sizeof(uint32_t));
        return;
    }
    for(size_t i=0;i<count;++i){
        uint32_t x=src[i];
        dst[i]=(x&0xff00ff00u)|((x&0xffu)<<16)|((x>>16)&0xffu);
    }
}
}
