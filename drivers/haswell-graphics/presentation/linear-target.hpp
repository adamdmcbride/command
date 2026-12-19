// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#import <Metal/Metal.h>
#include <IOSurface/IOSurface.h>
#include <dispatch/dispatch.h>
#include <cstring>
#include <unistd.h>
#if defined(__x86_64__)
#include <immintrin.h>
#endif

namespace xe {
// Optional path for single-sample, full-frame BGRA8 draws. One command at
// a time. The IOSurface pool is independently leased by the caller.
class LinearTarget final {
public:
    enum class Copy { Standard, Streaming, Parallel };
    enum class Pass { Render, PackedCompute };
    // An optional surface must be locked during creation and while writing.
    // Hold it through the Metal allocation's last use, including GPU completion.
    LinearTarget(id<MTLDevice> device, size_t width, size_t height,
                 Pass pass = Pass::Render, IOSurfaceRef surface = nullptr)
        : w(width), h(height), packed(pass == Pass::PackedCompute), direct(surface != nullptr) {
        if (!device || !w || !h || w > (SIZE_MAX-255)/4) return;
        if (packed && w%256) return; // 64 threads writing four pixels each
        pitch = (w*4+255) & ~size_t(255);
        if (h > SIZE_MAX/pitch || pitch*h > device.maxBufferLength) return;
        if (direct) {
            void *base = IOSurfaceGetBaseAddress(surface);
            if (!base || IOSurfaceIsInUse(surface) || IOSurfaceGetPlaneCount(surface) ||
                IOSurfaceGetPixelFormat(surface) != 0x42475241 || IOSurfaceGetBytesPerElement(surface) != 4 ||
                IOSurfaceGetWidth(surface) != w || IOSurfaceGetHeight(surface) != h ||
                IOSurfaceGetBytesPerRow(surface) != pitch || IOSurfaceGetAllocSize(surface) < pitch*h ||
                uintptr_t(base) % getpagesize() || (pitch*h) % getpagesize()) return;
            id owner = (__bridge id)surface;
            data = [device newBufferWithBytesNoCopy:base length:pitch*h
                options:MTLResourceStorageModeShared deallocator:^(void *, NSUInteger) {
                    (void)owner;
                }];
            if (data.contents != base || data.length < pitch*h) return;
        } else {
            data = [device newBufferWithLength:pitch*h options:MTLResourceStorageModeShared];
        }
        if (!data.contents) return;
        auto format = packed ? MTLPixelFormatRGBA32Uint : MTLPixelFormatBGRA8Unorm;
        size_t columns = packed ? w/4 : w;
        auto desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                        width:columns height:h mipmapped:NO];
        desc.storageMode = MTLStorageModeShared;
        desc.usage = packed ? MTLTextureUsageShaderWrite : MTLTextureUsageRenderTarget;
        auto view = [data newTextureWithDescriptor:desc offset:0 bytesPerRow:pitch];
        if (packed) {
            // Use a complete linear row. HasVK rejects a one-texel image
            // whose declared stride exceeds its actual four-byte row.
            params = [device newBufferWithLength:512 options:MTLResourceStorageModeShared];
            if (!params.contents) return;
            auto input = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Uint
                              width:64 height:1 mipmapped:NO];
            input.storageMode = MTLStorageModeShared;
            input.usage = MTLTextureUsageShaderRead;
            args = [params newTextureWithDescriptor:input offset:0 bytesPerRow:256];
            if (!args || args.buffer != params || args.bufferOffset || args.bufferBytesPerRow != 256)
                return;
        }
        if (view && view.buffer == data && !view.bufferOffset && view.bufferBytesPerRow == pitch &&
            view.width == columns && view.height == h && view.pixelFormat == format) image = view;
    }
    LinearTarget(const LinearTarget&) = delete;
    LinearTarget& operator=(const LinearTarget&) = delete;
    bool ready() const { return image && !pending; }

    // The caller guarantees full coverage with blending disabled. Do not
    // discard existing pixels when they are needed by the draw.
    bool attach(id<MTLCommandBuffer> cmd, MTLRenderPassDescriptor *pass) {
        if (packed || !ready() || !cmd || !pass || cmd.device != image.device ||
            cmd.status != MTLCommandBufferStatusNotEnqueued) return false;
        auto color = pass.colorAttachments[0];
        color.texture = image;
        color.loadAction = initialized < 8 ? MTLLoadActionClear : MTLLoadActionDontCare;
        color.storeAction = MTLStoreActionStore;
        pending = cmd;
        return true;
    }

    // texture(0) receives four consecutive little-endian BGRA words per
    // invocation. texture(1) holds the frame parameter in texel (0,0).
    bool encodePacked(id<MTLCommandBuffer> cmd, id<MTLComputePipelineState> kernel,
                      uint32_t frame, MTLSize group = MTLSizeMake(64,1,1)) {
        if (!packed || !ready() || !cmd || !kernel || cmd.device != image.device ||
            kernel.device != image.device || !group.width || !group.height || group.depth != 1 ||
            (w/4)%group.width || h%group.height ||
            group.width > kernel.maxTotalThreadsPerThreadgroup/group.height ||
            cmd.status != MTLCommandBufferStatusNotEnqueued) return false;
        std::memcpy(params.contents, &frame, sizeof(frame));
        auto encoder = [cmd computeCommandEncoder];
        if (!encoder) return false;
        pending = cmd;
        [encoder setComputePipelineState:kernel];
        [encoder setTexture:image atIndex:0];
        [encoder setTexture:args atIndex:1];
        [encoder dispatchThreadgroups:MTLSizeMake(w/4/group.width,h/group.height,1)
              threadsPerThreadgroup:group];
        [encoder endEncoding];
        return true;
    }

    // The caller unlocks this slot only after the exact submitted command finishes.
    bool finishDirect(id<MTLCommandBuffer> cmd) {
        if (!direct || !pending || cmd != pending || cmd.status != MTLCommandBufferStatusCompleted)
            return false;
        if (initialized < 8) ++initialized;
        pending = nil;
        return true;
    }

    bool publish(id<MTLCommandBuffer> cmd, IOSurfaceRef dst, Copy method) {
        if (direct || !pending || cmd != pending || cmd.status != MTLCommandBufferStatusCompleted ||
            !dst || IOSurfaceIsInUse(dst) || IOSurfaceGetWidth(dst) != w ||
            IOSurfaceGetHeight(dst) != h || IOSurfaceGetBytesPerElement(dst) != 4 ||
            IOSurfaceGetPixelFormat(dst) != 0x42475241 || IOSurfaceGetPlaneCount(dst)) return false;
        size_t stride = IOSurfaceGetBytesPerRow(dst);
        if (stride < w*4 || stride > IOSurfaceGetAllocSize(dst)/h ||
            IOSurfaceLock(dst, 0, nullptr)) return false;
        auto out = static_cast<uint8_t*>(IOSurfaceGetBaseAddress(dst));
        auto in = static_cast<const uint8_t*>(data.contents);
        if (out && in) {
            if (stride != pitch || pitch != w*4) {
                for (size_t y=0; y<h; ++y) std::memcpy(out+y*stride,in+y*pitch,w*4);
            } else {
                size_t bytes = h*pitch;
                if (method == Copy::Parallel && bytes >= 8*1024*1024) {
                    // Both workers finish and fence their stores before unlock.
                    dispatch_apply(2, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0), ^(size_t i){
                        size_t offset = i*(bytes/2);
                        transfer(out+offset,in+offset,bytes/2);
                    });
                } else if (method == Copy::Standard) std::memcpy(out,in,bytes);
                else transfer(out,in,bytes);
            }
        }
        if (IOSurfaceUnlock(dst,0,nullptr) || !out || !in) return false;
        pending = nil;
        if (initialized < 8) ++initialized;
        return true;
    }

private:
    id<MTLBuffer> data = nil;
    id<MTLTexture> image = nil;
    id<MTLBuffer> params = nil;
    id<MTLTexture> args = nil;
    id<MTLCommandBuffer> pending = nil;
    size_t w, h, pitch = 0;
    const bool packed;
    const bool direct;
    unsigned initialized = 0;

    static void transfer(uint8_t *out, const uint8_t *in, size_t bytes) {
#if defined(__x86_64__)
        if (__builtin_cpu_supports("avx2") &&
            !((reinterpret_cast<uintptr_t>(out)|reinterpret_cast<uintptr_t>(in)|bytes)&127)) {
            stream(out,in,bytes);
            return;
        }
#endif
        std::memcpy(out,in,bytes);
    }
#if defined(__x86_64__)
    __attribute__((target("avx2")))
    static void stream(uint8_t *dst, const uint8_t *src, size_t size) {
        auto *out = reinterpret_cast<__m256i*>(dst);
        auto *in = reinterpret_cast<const __m256i*>(src);
        for (size_t i=0;i<size/32;i+=4) {
            auto a = _mm256_load_si256(in+i);
            auto b = _mm256_load_si256(in+i+1);
            auto c = _mm256_load_si256(in+i+2);
            auto d = _mm256_load_si256(in+i+3);
            _mm256_stream_si256(out+i,a);
            _mm256_stream_si256(out+i+1,b);
            _mm256_stream_si256(out+i+2,c);
            _mm256_stream_si256(out+i+3,d);
        }
        _mm_sfence();
    }
#endif
};
}
