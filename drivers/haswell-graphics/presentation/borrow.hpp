// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurface.h>
#include <atomic>
#include <memory>
#include <new>
#include <cstdint>

namespace xe {
// A provider owns one reference to a locked surface. The other belongs
// to the receiver. Acknowledgements stay on the receiver thread.
class Borrow {
    struct Read {
        IOSurfaceRef surface;
        uint64_t seq;
        std::atomic<bool> released{false};
        bool locked = false;
        Read(IOSurfaceRef s, uint64_t n) : surface(s), seq(n) { CFRetain(surface); }
        Read(const Read&) = delete;
        ~Read() {
            if (locked) IOSurfaceUnlock(surface,kIOSurfaceLockReadOnly,nullptr);
            CFRelease(surface);
        }
    };
    using Ref = std::shared_ptr<Read>;
    Ref current;
    static void release(void *info, const void*, size_t) noexcept {
        std::unique_ptr<Ref> ref(static_cast<Ref*>(info));
        (*ref)->released.store(true,std::memory_order_release);
    }
public:
    Borrow() = default;
    Borrow(const Borrow&) = delete;
    Borrow& operator=(const Borrow&) = delete;

    // Caller must release the returned CGImage. Null means fail the
    // frame without sending a successful acknowledgement.
    template<class Validate>
    CGImageRef image(IOSurfaceRef s, CGColorSpaceRef rgb, uint64_t seq, Validate validate) {
        if (current || !s || !rgb || IOSurfaceGetPlaneCount(s) ||
            IOSurfaceGetPixelFormat(s)!=0x42475241 || IOSurfaceGetBytesPerElement(s)!=4 ||
            CGColorSpaceGetModel(rgb)!=kCGColorSpaceModelRGB) return nullptr;
        const auto w=IOSurfaceGetWidth(s), h=IOSurfaceGetHeight(s), pitch=IOSurfaceGetBytesPerRow(s);
        if (!w || !h || w>pitch/4 || h>IOSurfaceGetAllocSize(s)/pitch) return nullptr;
        auto r=std::make_shared<Read>(s,seq);
        if (IOSurfaceLock(s,kIOSurfaceLockReadOnly,nullptr)) return nullptr;
        r->locked=true;
        auto data=static_cast<const uint8_t*>(IOSurfaceGetBaseAddress(s));
        if (!data || !validate(data,pitch)) return nullptr;
        std::unique_ptr<Ref> context(new Ref(r));
        auto provider=CGDataProviderCreateWithData(context.get(),data,pitch*h,release);
        if (!provider) return nullptr;
        context.release();
        auto result=CGImageCreate(w,h,8,32,pitch,rgb,
            CGBitmapInfo(kCGBitmapByteOrder32Little)|CGBitmapInfo(kCGImageAlphaPremultipliedFirst),
            provider,nullptr,false,kCGRenderingIntentDefault);
        CGDataProviderRelease(provider);
        if (result) current=std::move(r);
        return result;
    }
    bool pending() const { return !!current; }
    enum class Status { Waiting, Returned, Error };
    Status retire(uint64_t seq) {
        if (!current || seq!=current->seq) return Status::Error;
        if (!current->released.load(std::memory_order_acquire)) return Status::Waiting;
        if (IOSurfaceUnlock(current->surface,kIOSurfaceLockReadOnly,nullptr)) return Status::Error;
        current->locked=false;
        current.reset();
        return Status::Returned;
    }
};
}
