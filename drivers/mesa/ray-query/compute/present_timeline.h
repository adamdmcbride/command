// SPDX-License-Identifier: MIT
#pragma once
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>

// Monotonic return times of successful presentations. These intervals include
// host waits and pacing. They do not measure scanout or GPU completion.
// Query counts describe command recording, including possible re-recording.
template<class Chain, class Clock = std::chrono::steady_clock, unsigned Capacity = 8192>
class PresentTimeline {
    struct Row {
        int64_t ns;
        uint64_t recorded;
    };
    std::array<Row, Capacity> rows{};
    std::atomic_uint64_t recorded{};
    std::mutex lock;
    Chain first{};
    unsigned used = 0;
    bool mixed = false, overflow = false;

public:
    void query() { recorded.fetch_add(1, std::memory_order_relaxed); }

    void present(unsigned count, const Chain *chains) {
        std::lock_guard<std::mutex> guard(lock);
        // Boot screens may use a temporary swapchain. Start only on a
        // presentation following query recording. Keep every gap thereafter.
        if (!used && !recorded.load(std::memory_order_relaxed)) return;
        if (count != 1 || !chains || (used && first != chains[0])) {
            mixed = true;
            return;
        }
        if (used == Capacity) {
            overflow = true;
            return;
        }
        first = chains[0];
        auto now = Clock::now().time_since_epoch();
        rows[used++] = {std::chrono::duration_cast<std::chrono::nanoseconds>(now).count(),
                        recorded.exchange(0, std::memory_order_relaxed)};
    }

    // The device is quiescent on destruction. Refuse to combine unrelated
    // swapchains or to silently report a truncated interval series.
    template<class Emit>
    void finish(Emit emit) const {
        emit("timeline presents=%u mixed=%d overflow=%d", used, int(mixed), int(overflow));
        if (mixed || overflow) return;
        for (unsigned i = 1; i < used; ++i)
            emit("present_interval n=%u ns=%lld recorded=%llu", i,
                 static_cast<long long>(rows[i].ns - rows[i-1].ns),
                 static_cast<unsigned long long>(rows[i].recorded));
    }
};
