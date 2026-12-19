// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include "linear-target.hpp"

// Draw a full-screen pattern with no blending. Check every source pixel
// before passing the IOSurface to the video renderer.
struct TestLinear {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    id<MTLCommandQueue> queue = [device newCommandQueue];
    id<MTLRenderPipelineState> pipeline = nil;
    id<MTLComputePipelineState> compute = nil;
    xe::LinearTarget target;
    size_t width, height;

    TestLinear(size_t w, size_t h, bool packed=false)
        : target(device,w,h,packed ? xe::LinearTarget::Pass::PackedCompute :
                                    xe::LinearTarget::Pass::Render), width(w), height(h) {
        if (!target.ready() || !queue) return;
        NSString *source = @R"msl(
#include <metal_stdlib>
using namespace metal;
vertex float4 vs(uint i [[vertex_id]]) {
    return float4(i==1?3.f:-1.f,i==2?3.f:-1.f,0,1);
}
fragment float4 fs(float4 pos [[position]],constant uint &n [[buffer(0)]]) {
    uint g = 48 + (uint(pos.x) + 4*n + uint(pos.y)/3) % 192;
    return float4(25,g,73,255)/255.f;
}
kernel void four(texture2d<uint,access::write> output [[texture(0)]],
                 texture2d<uint,access::read> args [[texture(1)]],
                 uint2 p [[thread_position_in_grid]]) {
    uint n=args.read(uint2(0)).x;
    uint4 x=4*p.x+uint4(0,1,2,3);
    uint4 g=48u+(x+4*n+p.y/3)%192u;
    output.write(uint4(0xff190049u)|(g<<8),p);
}
)msl";
        NSError *error = nil;
        auto library = [device newLibraryWithSource:source options:nil error:&error];
        if (!library) { NSLog(@"%@",error); return; }
        if (packed) {
            compute=[device newComputePipelineStateWithFunction:[library newFunctionWithName:@"four"]
                                                     error:&error];
            if (!compute) NSLog(@"%@",error);
            return;
        }
        auto desc = [MTLRenderPipelineDescriptor new];
        desc.vertexFunction = [library newFunctionWithName:@"vs"];
        desc.fragmentFunction = [library newFunctionWithName:@"fs"];
        desc.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
        pipeline = [device newRenderPipelineStateWithDescriptor:desc error:&error];
        if (!pipeline) NSLog(@"%@",error);
    }
    bool draw(IOSurfaceRef surface, unsigned n) {
        if (!pipeline && !compute) return false;
        auto cmd = [queue commandBuffer];
        auto pass = [MTLRenderPassDescriptor renderPassDescriptor];
        if (compute) {
            if (target.attach(cmd,pass) || target.encodePacked(cmd,nil,n) ||
                !target.encodePacked(cmd,compute,n) || target.encodePacked(cmd,compute,n+1))
                return false;
        } else {
            if (!target.attach(cmd,pass) || target.attach(cmd,pass)) return false;
            auto load = n<8 ? MTLLoadActionClear : MTLLoadActionDontCare;
            if (pass.colorAttachments[0].loadAction!=load) return false;
            auto encoder = [cmd renderCommandEncoderWithDescriptor:pass];
            if (!encoder) return false;
            [encoder setRenderPipelineState:pipeline];
            [encoder setFragmentBytes:&n length:sizeof(n) atIndex:0];
            [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [encoder endEncoding];
        }
        using Copy = xe::LinearTarget::Copy;
        Copy methods[] = { Copy::Standard, Copy::Streaming, Copy::Parallel };
        auto copy = methods[n%3];
        if (target.publish(cmd,surface,copy)) return false;
        [cmd commit];
        [cmd waitUntilCompleted];
        if (target.publish([queue commandBuffer],surface,copy)) return false;
        IOSurfaceIncrementUseCount(surface);
        bool early = target.publish(cmd,surface,copy);
        IOSurfaceDecrementUseCount(surface);
        if (early || !target.publish(cmd,surface,copy) || target.publish(cmd,surface,copy))
            return false;
        return matches(surface,n);
    }
    bool matches(IOSurfaceRef surface,unsigned n) const {
        if (IOSurfaceLock(surface,kIOSurfaceLockReadOnly,nullptr)) return false;
        auto base = static_cast<const uint8_t*>(IOSurfaceGetBaseAddress(surface));
        bool ok = base != nullptr;
        for (size_t y=0; ok && y<height; ++y) {
            auto row = reinterpret_cast<const uint32_t*>(base+y*IOSurfaceGetBytesPerRow(surface));
            for (size_t x=0; x<width; ++x) {
                if (row[x]!=0xff193049u+(((x+4*n+y/3)%192)<<8)) { ok=false; break; }
            }
        }
        return !IOSurfaceUnlock(surface,kIOSurfaceLockReadOnly,nullptr) && ok;
    }
};
