// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#import <QuartzCore/QuartzCore.h>
#import <IOSurface/IOSurface.h>
#import "surface.hpp"

// One distinct IOSurface per slot, one dedicated layer. Keep both alive
// until every slot retires. All calls run on the main thread.
typedef struct {
    IOSurfaceRef surface;
    XeLease lease;
} XeSlot;

static inline void xeSetImage(CALayer *layer, IOSurfaceRef image) {
    [CATransaction begin];
    [CATransaction setDisableActions:YES];
    layer.contents = (__bridge id)image;
    [CATransaction commit];
    [CATransaction flush];
}

static inline bool xePublish(CALayer *layer, XeSlot *slot, uint64_t seq) {
    if (!layer || !slot || !slot->surface || ![NSThread isMainThread] ||
        !xeAcquire(&slot->lease, seq, IOSurfaceIsInUse(slot->surface))) return false;
    xeSetImage(layer, slot->surface);
    slot->lease.observed = IOSurfaceIsInUse(slot->surface);
    return true;
}

static inline bool xeCanReturn(CALayer *layer, XeSlot *slot, uint64_t seq) {
    if (!layer || !slot || !slot->surface || ![NSThread isMainThread]) return false;
    return xeRetire(&slot->lease, seq, layer.contents == (__bridge id)slot->surface,
                    IOSurfaceIsInUse(slot->surface));
}
