// SPDX-License-Identifier: BSD-2-Clause
#include "video-slot.hpp"
#include <algorithm>
#include <climits>

@interface XePixelToken : NSObject {
@public
    std::shared_ptr<std::atomic<bool>> flag;
}
@end
@implementation XePixelToken
- (void)dealloc {
    if (flag) flag->store(true, std::memory_order_release);
}
@end

namespace xe {
bool VideoSlot::enqueue(AVSampleBufferVideoRenderer *renderer, IOSurfaceRef surface, uint64_t seq) {
    if (![NSThread isMainThread] || released || !surface || seq > INT64_MAX ||
        !renderer.isReadyForMoreMediaData || IOSurfaceIsInUse(surface) ||
        IOSurfaceGetPixelFormat(surface) != kCVPixelFormatType_32BGRA ||
        IOSurfaceGetPlaneCount(surface) != 0 || IOSurfaceGetBytesPerElement(surface) != 4)
        return false;

    CVPixelBufferRef buffer = nullptr;
    if (CVPixelBufferCreateWithIOSurface(nullptr, surface, nullptr, &buffer) != kCVReturnSuccess)
        return false;
    CMVideoFormatDescriptionRef format = nullptr;
    auto rc = CMVideoFormatDescriptionCreateForImageBuffer(nullptr, buffer, &format);
    if (rc || CVPixelBufferGetIOSurface(buffer) != surface) {
        if (format) CFRelease(format);
        CFRelease(buffer);
        return false;
    }
    CMSampleTimingInfo timing{CMTimeMake(1,60), CMTimeMake(seq,60), kCMTimeInvalid};
    CMSampleBufferRef sample = nullptr;
    rc = CMSampleBufferCreateReadyWithImageBuffer(nullptr, buffer, format, &timing, &sample);
    CFRelease(format);
    if (rc) {
        CFRelease(buffer);
        return false;
    }
    auto array = CMSampleBufferGetSampleAttachmentsArray(sample, true);
    if (!array || CFArrayGetCount(array) != 1) {
        CFRelease(sample);
        CFRelease(buffer);
        return false;
    }
    auto dict = (CFMutableDictionaryRef)CFArrayGetValueAtIndex(array, 0);
    CFDictionarySetValue(dict, kCMSampleAttachmentKey_DisplayImmediately, kCFBooleanTrue);
    XePixelToken *token = [XePixelToken new];
    token->flag = released = std::make_shared<std::atomic<bool>>(false);
    CVBufferSetAttachment(buffer, CFSTR("local.haswell.use"), (__bridge CFTypeRef)token,
                          kCVAttachmentMode_ShouldNotPropagate);
    source = surface;
    sequence = seq;
    observed = false;
    [renderer enqueueSampleBuffer:sample];
    CFRelease(sample);
    CFRelease(buffer);
    return true;
}

bool VideoSlot::selected(AVSampleBufferVideoRenderer *renderer, uint64_t seq) {
    if (![NSThread isMainThread] || !released || seq != sequence || !renderer) return false;
    if (observed) return true;
    auto buffer = [renderer copyDisplayedPixelBuffer];
    if (!buffer) return false;
    auto surface = CVPixelBufferGetIOSurface(buffer);
    observed = surface && IOSurfaceGetID(surface) == IOSurfaceGetID(source);
    CFRelease(buffer);
    return observed;
}

bool VideoSlot::retire(IOSurfaceRef surface, uint64_t seq) {
    if (![NSThread isMainThread] || !released || !observed || seq != sequence ||
        source != surface || !released->load(std::memory_order_acquire) ||
        IOSurfaceIsInUse(surface)) return false;
    released.reset();
    source = nullptr;
    return true;
}

bool finishVideo(AVSampleBufferVideoRenderer *renderer, size_t w, size_t h, uint64_t seq) {
    if (![NSThread isMainThread] || !renderer || !w || !h || w > INT_MAX/4 || h > INT_MAX)
        return false;
    // A CVPixelBuffer allocated here would already count as a user of
    // its own surface, which would fail the same idle check as a busy slot.
    auto blank = IOSurfaceCreate((__bridge CFDictionaryRef)@{
        (__bridge NSString*)kIOSurfaceWidth:@(w),
        (__bridge NSString*)kIOSurfaceHeight:@(h),
        (__bridge NSString*)kIOSurfaceBytesPerElement:@4,
        (__bridge NSString*)kIOSurfacePixelFormat:@(kCVPixelFormatType_32BGRA)});
    if (!blank) return false;
    if (IOSurfaceLock(blank, 0, nullptr)) {
        CFRelease(blank);
        return false;
    }
    auto base = static_cast<uint8_t*>(IOSurfaceGetBaseAddress(blank));
    size_t stride = IOSurfaceGetBytesPerRow(blank);
    bool valid = base && stride >= w*4 && stride <= IOSurfaceGetAllocSize(blank)/h;
    if (valid) {
        for (size_t y = 0; y < h; ++y) {
            auto row = reinterpret_cast<uint32_t*>(base + y*stride);
            std::fill_n(row, w, 0xff000000u);
        }
    }
    VideoSlot tail;
    bool sent = !IOSurfaceUnlock(blank, 0, nullptr) && valid &&
                tail.enqueue(renderer, blank, seq);
    CFRelease(blank);
    return sent;
}
}
