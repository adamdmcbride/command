// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#import <AVFoundation/AVFoundation.h>
#include <atomic>
#include <memory>

namespace xe {
// Use one slot per IOSurface, with a single writer and a single dedicated
// renderer. Main thread only. The owner must keep the surface alive.
class VideoSlot final {
    std::shared_ptr<std::atomic<bool>> released;
    IOSurfaceRef source = nullptr;
    uint64_t sequence = 0;
    bool observed = false;
public:
    VideoSlot() = default;
    VideoSlot(const VideoSlot&) = delete;
    VideoSlot& operator=(const VideoSlot&) = delete;

    bool enqueue(AVSampleBufferVideoRenderer *, IOSurfaceRef, uint64_t);
    bool selected(AVSampleBufferVideoRenderer *, uint64_t);
    // Call only after successfully submitting a replacement image.
    bool retire(IOSurfaceRef, uint64_t);
};

// Enqueue an independent black frame once after selecting the final frame.
// Continue pumping events and checking retire() on all outstanding slots.
bool finishVideo(AVSampleBufferVideoRenderer *, size_t, size_t, uint64_t);
}
