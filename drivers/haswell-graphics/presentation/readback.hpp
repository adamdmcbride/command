// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#import <Metal/Metal.h>
#include <IOSurface/IOSurface.h>
#include <cstring>

namespace xe {
// One serialized stream. The source texture is GPU-private, independent of
// the IOSurface lease. A second encode must wait until the CPU copy finishes.
class Readback final {
    id<MTLBuffer> staging = nil;
    id<MTLCommandBuffer> pending = nil;
    size_t width, height, pitch;
public:
    Readback(id<MTLDevice> device, size_t w, size_t h)
        : width(w), height(h), pitch(0) {
        if (!device || !w || !h || w > (SIZE_MAX-255)/4) return;
        pitch = (w*4+255) & ~size_t(255);
        if (h > SIZE_MAX/pitch) return;
        staging = [device newBufferWithLength:pitch*h options:MTLResourceStorageModeShared];
    }
    Readback(const Readback&) = delete;
    Readback& operator=(const Readback&) = delete;

    bool ready() const { return staging && staging.contents && !pending; }

    bool encode(id<MTLCommandBuffer> cmd, id<MTLTexture> src) {
        if (!ready() || !cmd || !src || src.width!=width || src.height!=height ||
            src.pixelFormat!=MTLPixelFormatBGRA8Unorm || src.textureType!=MTLTextureType2D ||
            src.sampleCount!=1 || src.device!=staging.device || cmd.device!=staging.device)
            return false;
        auto blit = [cmd blitCommandEncoder];
        if (!blit) return false;
        [blit copyFromTexture:src sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                   sourceSize:MTLSizeMake(width,height,1) toBuffer:staging destinationOffset:0
       destinationBytesPerRow:pitch destinationBytesPerImage:pitch*height];
        [blit endEncoding];
        pending = cmd;
        return true;
    }

    bool publish(id<MTLCommandBuffer> cmd, IOSurfaceRef surface) {
        if (!pending || pending != cmd || cmd.status!=MTLCommandBufferStatusCompleted ||
            !surface || IOSurfaceIsInUse(surface) || IOSurfaceGetWidth(surface)!=width ||
            IOSurfaceGetHeight(surface)!=height || IOSurfaceGetPixelFormat(surface)!=0x42475241 ||
            IOSurfaceGetPlaneCount(surface) || IOSurfaceGetBytesPerElement(surface)!=4)
            return false;
        const size_t stride=IOSurfaceGetBytesPerRow(surface);
        if (stride<width*4 || stride>IOSurfaceGetAllocSize(surface)/height ||
            IOSurfaceLock(surface,0,nullptr)) return false;
        auto dst=static_cast<uint8_t*>(IOSurfaceGetBaseAddress(surface));
        auto src=static_cast<const uint8_t*>(staging.contents);
        if (dst && src) {
            if (stride==pitch && pitch==width*4) std::memcpy(dst,src,pitch*height);
            else for (size_t y=0;y<height;++y)
                std::memcpy(dst+y*stride,src+y*pitch,width*4);
        }
        if (IOSurfaceUnlock(surface,0,nullptr) || !dst || !src) return false;
        pending = nil;
        return true;
    }
};
}
