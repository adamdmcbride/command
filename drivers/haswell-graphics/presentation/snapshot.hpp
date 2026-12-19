// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include <CoreGraphics/CoreGraphics.h>
#include <IOSurface/IOSurface.h>
#include <cstdint>

extern "C" {
uint8_t *xe_snapshot(const uint8_t *, size_t, size_t, size_t, size_t);
void xe_release(void *, const void *, size_t);
size_t xe_live_bytes();
}

// Called with a read lock on a single-plane BGRA surface. On success
// the CGImage owns immutable pixels independent of the producer.
inline CGImageRef xeImage(IOSurfaceRef s, CGColorSpaceRef rgb) {
    if (!s || !rgb || IOSurfaceGetPlaneCount(s) != 0 ||
        IOSurfaceGetPixelFormat(s) != 0x42475241 || IOSurfaceGetBytesPerElement(s) != 4)
        return nullptr;
    const auto w = IOSurfaceGetWidth(s), h = IOSurfaceGetHeight(s);
    const auto pitch = IOSurfaceGetBytesPerRow(s);
    if (!h || !w || !pitch || h > IOSurfaceGetAllocSize(s) / pitch) return nullptr;
    auto src = static_cast<const uint8_t *>(IOSurfaceGetBaseAddress(s));
    auto bytes = xe_snapshot(src, h * pitch, pitch, w, h);
    if (!bytes) return nullptr;
    const size_t size = w * 4 * h;
    auto provider = CGDataProviderCreateWithData(nullptr, bytes, size, xe_release);
    if (!provider) {
        xe_release(nullptr, bytes, size);
        return nullptr;
    }
    auto image = CGImageCreate(w,h,8,32,w*4,rgb,
        CGBitmapInfo(kCGBitmapByteOrder32Little) | CGBitmapInfo(kCGImageAlphaPremultipliedFirst),
        provider,nullptr,false,kCGRenderingIntentDefault);
    CGDataProviderRelease(provider);
    return image;
}
