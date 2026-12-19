// SPDX-License-Identifier: BSD-2-Clause
#import <AppKit/AppKit.h>
#import "layer.hpp"
#include "snapshot.hpp"
#include "borrow.hpp"
#include "choose.hpp"
#include "test-linear.hpp"
#include <memory>
#include "video-slot.hpp"

static void pump(void) {
    NSDate *end = [NSDate dateWithTimeIntervalSinceNow:0.002];
    NSEvent *event = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:end
                                          inMode:NSDefaultRunLoopMode dequeue:YES];
    if (event) [NSApp sendEvent:event];
    [NSApp updateWindows];
}

static bool fill(IOSurfaceRef image, unsigned n) {
    if (IOSurfaceIsInUse(image) || IOSurfaceLock(image, 0, NULL)) return false;
    auto base = static_cast<uint8_t *>(IOSurfaceGetBaseAddress(image));
    if (base) {
        for (unsigned y = 0; y < IOSurfaceGetHeight(image); y++) {
            uint32_t *line = (uint32_t *)(base + y * IOSurfaceGetBytesPerRow(image));
            for (unsigned x = 0; x < IOSurfaceGetWidth(image); x++)
                line[x] = 0xff193049 + (((x + n * 4 + y / 3) % 224) << 8);
        }
    }
    return IOSurfaceUnlock(image, 0, NULL) == 0 && base;
}

static bool testCopy(IOSurfaceRef s) {
    auto space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    if (!space || !fill(s,0) || IOSurfaceLock(s,kIOSurfaceLockReadOnly,nullptr)) return false;
    auto image = xeImage(s,space);
    CGColorSpaceRelease(space);
    auto rc = IOSurfaceUnlock(s,kIOSurfaceLockReadOnly,nullptr);
    if (!image) return false;
    bool ok = !rc && xe_live_bytes()==768*480*4 && fill(s,1);
    auto copy = CGDataProviderCopyData(CGImageGetDataProvider(image));
    uint32_t first = 0;
    if (copy) {
        if (CFDataGetLength(copy)==768*480*4)
            CFDataGetBytes(copy,CFRangeMake(0,4),reinterpret_cast<UInt8*>(&first));
        CFRelease(copy);
    }
    CGImageRelease(image);
    return ok && first==0xff193049 && xe_live_bytes()==0;
}

int main(int argc, const char **argv) {
    bool attach = argc==2 && !strcmp(argv[1],"--surface");
    bool packed = argc==2 && !strcmp(argv[1],"--packed-video");
    bool gpu = packed || (argc==2 && !strcmp(argv[1],"--linear-video"));
    bool video = gpu || (argc==2 && !strcmp(argv[1],"--video"));
    if (argc!=1 && !attach && !video) return 7;
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyAccessory];
        [NSApp finishLaunching];
        if (!NSScreen.mainScreen) return 1;
        NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,384,240)
            styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
        window.title = @"Shared surface test";
        window.releasedWhenClosed = NO;
        window.contentView.wantsLayer = YES;
        AVSampleBufferDisplayLayer *display = video ? [AVSampleBufferDisplayLayer layer] : nil;
        CALayer *layer = video ? display : [CALayer layer];
        auto renderer = display.sampleBufferRenderer;
        auto producer = gpu ? std::make_unique<TestLinear>(768,480,packed) : nullptr;
        xe::VideoSlot slots[3];
        int current = -1;
        unsigned selected = 0;
        bool drained = false;
        layer.frame = window.contentView.bounds;
        [window.contentView.layer addSublayer:layer];
        XeSlot pool[3] = {};
        for (unsigned i=0; i<3; i++) {
            pool[i].surface = IOSurfaceCreate((__bridge CFDictionaryRef)@{
                (__bridge NSString *)kIOSurfaceWidth:@768, (__bridge NSString *)kIOSurfaceHeight:@480,
                (__bridge NSString *)kIOSurfaceBytesPerElement:@4,
                (__bridge NSString *)kIOSurfacePixelFormat:@(0x42475241)});
            if (!pool[i].surface) return 2;
        }
        if (!testCopy(pool[0].surface)) return 6;
        puts("PASS immutable copy survived producer overwrite and released");
        [window center];
        [window orderFrontRegardless];
        unsigned sent=0, returned=0, visible=0;
        xe::Borrow borrows[3];
        unsigned pending[3]={60,60,60};
        unsigned cursor=0;
        auto rgb=CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        if (!rgb) return 8;
        double next = CACurrentMediaTime()+0.1, deadline=next+10;
        while (returned<60) @autoreleasepool {
            pump();
            double now = CACurrentMediaTime();
            if (now>deadline) return 3;
            if (video) {
                if (renderer.status == AVQueuedSampleBufferRenderingStatusFailed) return 11;
                if (current >= 0 && selected < sent && slots[current].selected(renderer,sent-1))
                    ++selected;
            }
            for (int i=0; i<3; i++) {
                XeSlot *slot=&pool[i];
                if (pending[i]==60) continue;
                if (video) {
                    if (i==current) continue;
                    if (slots[i].retire(slot->surface,pending[i]+1) ||
                        slots[i].retire(pool[(i+1)%3].surface,pending[i])) return 12;
                    if (!slots[i].retire(slot->surface,pending[i])) continue;
                    if (slots[i].retire(slot->surface,pending[i])) return 13;
                } else if (attach) {
                    if (!xeCanReturn(layer,slot,pending[i])) continue;
                } else {
                    auto state=borrows[i].retire(pending[i]);
                    if (state==xe::Borrow::Status::Error) return 9;
                    if (state==xe::Borrow::Status::Waiting) continue;
                }
                pending[i]=60;
                returned++;
            }
            if (now<next) continue;
            if (video && (selected!=sent || !renderer.isReadyForMoreMediaData)) continue;
            if (sent==60) {
                if (video) {
                    if (!drained && !xe::finishVideo(renderer,768,480,sent)) return 14;
                    drained = true;
                    current = -1;
                } else if (layer.contents) xeSetImage(layer, NULL);
                continue;
            }
            auto i=xeAvailable(pending,3,60,cursor);
            if (i==3) continue;
            XeSlot *slot=&pool[i];
            if (!(gpu ? producer->draw(slot->surface,sent) : fill(slot->surface,sent))) return 4;
            if (video) {
                if (!slots[i].enqueue(renderer,slot->surface,sent)) return 15;
                if (slots[i].enqueue(renderer,slot->surface,sent) ||
                    slots[i].selected(renderer,sent+1) ||
                    slots[i].retire(slot->surface,sent)) return 16;
                current = static_cast<int>(i);
            } else if (attach) {
                if (!xePublish(layer,slot,sent)) return 4;
            } else {
                auto image=borrows[i].image(slot->surface,rgb,sent,
                    [sent](const uint8_t *data,size_t) {
                        uint32_t pixel=0;
                        memcpy(&pixel,data,sizeof(pixel));
                        return pixel==0xff193049u+((sent*4%224)<<8);
                    });
                if (!image) return 10;
                [CATransaction begin];
                [CATransaction setDisableActions:YES];
                layer.contents=(__bridge id)image;
                [CATransaction commit];
                [CATransaction flush];
                CGImageRelease(image);
            }
            cursor=(i+1)%3;
            pending[i]=sent;
            if (window.occlusionState & NSWindowOcclusionStateVisible) visible++;
            next=now+1.0/60;
            sent++;
        }
        CGColorSpaceRelease(rgb);
        [window orderOut:nil];
        [window close];
        for (int i=0; i<3; i++) CFRelease(pool[i].surface);
        printf("published=%u released=%u visibleDuring=%u\n", sent, returned, visible);
        if (video && (!drained || selected!=sent)) return 17;
        return visible ? 0 : 5;
    }
}
