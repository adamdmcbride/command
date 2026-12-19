// SPDX-License-Identifier: BSD-2-Clause
#include "borrow.hpp"
#include <cassert>
#include <cstdio>
#include <thread>
int main() {
    auto props=CFDictionaryCreateMutable(nullptr,0,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
    auto add=[&](CFStringRef key, int value) {
        auto n=CFNumberCreate(nullptr,kCFNumberIntType,&value);
        CFDictionarySetValue(props,key,n); CFRelease(n);
    };
    add(kIOSurfaceWidth,31); add(kIOSurfaceHeight,23);
    add(kIOSurfacePixelFormat,0x42475241); add(kIOSurfaceBytesPerElement,4);
    auto s=IOSurfaceCreate(props); CFRelease(props); assert(s);
    auto rgb=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    using Status=xe::Borrow::Status;
    auto check=[&](auto data,size_t pitch) {
        return data==IOSurfaceGetBaseAddress(s) && pitch==IOSurfaceGetBytesPerRow(s);
    };
    xe::Borrow slot;
    assert(!slot.image(s,rgb,1,[](auto,auto){return false;}));
    assert(!slot.pending());
    for (uint64_t seq=UINT32_MAX;seq<UINT32_MAX+64ULL;seq++) {
        auto im=slot.image(s,rgb,seq,check); assert(im);
        assert(!slot.image(s,rgb,seq+1,check));
        assert(slot.retire(seq-1)==Status::Error);
        auto owner=CGDataProviderRetain(CGImageGetDataProvider(im));
        CGImageRelease(im);
        assert(slot.retire(seq)==Status::Waiting);
        std::thread worker([owner]{CGDataProviderRelease(owner);});
        worker.join();
        assert(slot.retire(seq)==Status::Returned);
        assert(slot.retire(seq)==Status::Error);
    }
    CGImageRef im;
    { xe::Borrow abandoned; im=abandoned.image(s,rgb,100,check);assert(im); }
    CGColorSpaceRelease(rgb); CFRelease(s); CGImageRelease(im);
    puts("PASS 64 provider handoffs, delayed callback, stale sequence, teardown");
}
