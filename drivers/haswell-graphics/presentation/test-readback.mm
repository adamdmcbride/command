// SPDX-License-Identifier: BSD-2-Clause
#include "readback.hpp"
#include "test-linear.hpp"
#include <memory>
#include <cstdio>
static IOSurfaceRef makeSurface(size_t w,size_t h) {
    return IOSurfaceCreate((__bridge CFDictionaryRef)@{
        (__bridge NSString*)kIOSurfaceWidth:@(w),
        (__bridge NSString*)kIOSurfaceHeight:@(h),
        (__bridge NSString*)kIOSurfaceBytesPerElement:@4,
        (__bridge NSString*)kIOSurfacePixelFormat:@(0x42475241)});
}
static bool checkDirect(TestLinear &p, IOSurfaceRef dst) {
    using Target = xe::LinearTarget;
    if (IOSurfaceLock(dst,0,nullptr)) return false;
    IOSurfaceIncrementUseCount(dst);
    Target busy(p.device,p.width,p.height,Target::Pass::PackedCompute,dst);
    IOSurfaceDecrementUseCount(dst);
    Target wrong(p.device,p.width,p.height-1,Target::Pass::PackedCompute,dst);
    Target t(p.device,p.width,p.height,Target::Pass::PackedCompute,dst);
    if (IOSurfaceUnlock(dst,0,nullptr) || busy.ready() || wrong.ready() || !t.ready())
        return false;
    for (unsigned n=30;n<42;n++) @autoreleasepool {
        if (IOSurfaceLock(dst,0,nullptr)) return false;
        auto cmd=[p.queue commandBuffer];
        for (auto bad : {MTLSizeMake(0,1,1),MTLSizeMake(1,0,1),MTLSizeMake(64,1,2),
                         MTLSizeMake(63,1,1),MTLSizeMake(64,3,1),MTLSizeMake(640,1600,1)})
            if (t.encodePacked(cmd,p.compute,n,bad) || !t.ready()) return false;
        const MTLSize shapes[] = {MTLSizeMake(64,1,1), MTLSizeMake(32,2,1),
                                  MTLSizeMake(16,4,1), MTLSizeMake(128,1,1)};
        if (!t.encodePacked(cmd,p.compute,n,shapes[n%4]) || t.finishDirect(cmd)) return false;
        [cmd commit];
        [cmd waitUntilCompleted];
        if (t.publish(cmd,dst,Target::Copy::Standard) || t.finishDirect([p.queue commandBuffer]) ||
            !t.finishDirect(cmd) || t.finishDirect(cmd) || !t.ready()) return false;
        if (IOSurfaceUnlock(dst,0,nullptr) || !p.matches(dst,n)) return false;
    }
    return true;
}
// Each independent pass needs its own output and parameter buffer. A common
// command completion does not release a surface that the consumer still owns.
static bool checkGroup(TestLinear &p, IOSurfaceRef dst) {
    using Target=xe::LinearTarget;
    std::unique_ptr<Target> targets[4];
    for(auto &t:targets)
        t=std::make_unique<Target>(p.device,p.width,p.height,Target::Pass::PackedCompute);
    for(unsigned first:{0u,4u})@autoreleasepool{
        auto cmd=[p.queue commandBuffer];
        for(unsigned i=0;i<4;i++)
            if(!targets[i]->encodePacked(cmd,p.compute,first+i))return false;
        [cmd commit];
        [cmd waitUntilCompleted];
        IOSurfaceIncrementUseCount(dst);
        bool busy=targets[0]->publish(cmd,dst,Target::Copy::Parallel);
        IOSurfaceDecrementUseCount(dst);
        if(busy)return false;
        for(unsigned i:{2u,1u,3u,0u}){
            auto &t=*targets[i];
            if(t.ready() || !t.publish(cmd,dst,Target::Copy::Parallel) ||
               !p.matches(dst,first+i) || !t.ready())return false;
            if(i && targets[0]->ready())return false;
        }
    }
    return true;
}
static int check(id<MTLDevice> dev, unsigned w, unsigned h) {
    auto queue=[dev newCommandQueue];
    xe::Readback readback(dev,w,h);
    auto desc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
            width:w height:h mipmapped:NO];
    desc.storageMode=MTLStorageModePrivate;
    desc.usage=MTLTextureUsageRenderTarget;
    auto texture=[dev newTextureWithDescriptor:desc];
    auto dst=makeSurface(w,h), wrong=makeSurface(w+1,h);
    if(!readback.ready() || !queue || !dst || !wrong || !texture)return 1;
    for(unsigned i=0;i<24;++i)@autoreleasepool{
        auto cmd=[queue commandBuffer];
        auto pass=[MTLRenderPassDescriptor renderPassDescriptor];
        auto color=pass.colorAttachments[0];
        color.texture=texture;
        color.loadAction=MTLLoadActionClear;
        color.clearColor=MTLClearColorMake(i%2,0,1-i%2,1);
        color.storeAction=MTLStoreActionStore;
        auto enc=[cmd renderCommandEncoderWithDescriptor:pass];
        [enc endEncoding];
        if(!enc || !readback.encode(cmd,texture) || readback.encode(cmd,texture)
          || readback.publish(cmd,dst))return 2;
        [cmd commit];[cmd waitUntilCompleted];
        if(readback.publish(cmd,wrong) || readback.publish([queue commandBuffer],dst))return 3;
        IOSurfaceIncrementUseCount(dst);
        bool busy=readback.publish(cmd,dst);
        IOSurfaceDecrementUseCount(dst);
        if(busy || !readback.publish(cmd,dst) || readback.publish(cmd,dst))return 4;
        if(IOSurfaceLock(dst,kIOSurfaceLockReadOnly,nullptr))return 5;
        auto base=static_cast<const uint8_t*>(IOSurfaceGetBaseAddress(dst));
        for(unsigned y=0;y<h;y++){
            auto row=reinterpret_cast<const uint32_t*>(base+y*IOSurfaceGetBytesPerRow(dst));
            for(unsigned x=0;x<w;x++)if(row[x]!=(i%2?0xffff0000u:0xff0000ffu))return 6;
        }
        if(IOSurfaceUnlock(dst,kIOSurfaceLockReadOnly,nullptr))return 7;
    }
    TestLinear linear(w,h);
    TestLinear packed(w,h,true);
    if (packed.target.ready() != (w%256 == 0)) return 10;
    for(unsigned i=0;i<24;++i)@autoreleasepool{
        if(!linear.draw(dst,i))return 9;
        if(packed.target.ready() && !packed.draw(dst,i))return 11;
    }
    if(packed.target.ready()){
        if(!checkGroup(packed,dst))return 12;
        if(!checkDirect(packed,dst))return 13;
        std::puts("PASS 12 direct IOSurface writes, busy, shape, early, wrong and duplicate completions");
        std::puts("PASS 24 packed compute frames plus two groups of four, out-of-order publication and reuse");
    }
    else std::puts("PASS packed compute rejected a partial threadgroup");
    CFRelease(dst);CFRelease(wrong);
    std::printf("PASS %s %ux%u 24 readbacks and 24 linear frames, stale, busy, duplicate and shape checks\n",
                dev.name.UTF8String,w,h);
    return 0;
}
int main(){@autoreleasepool{
    auto dev=MTLCreateSystemDefaultDevice();
    if(!dev)return 8;
    if(int rc=check(dev,257,193))return rc;
    return check(dev,2560,1600);
}}
