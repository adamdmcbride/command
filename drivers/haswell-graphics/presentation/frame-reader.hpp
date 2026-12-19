// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

namespace xe {
// One producer. Submit unlocked frames only after GPU completion. A successful
// wait returns ownership of that ticket. An error stops the stream. The owner
// retains all slots through shutdown, even when a read or submission fails.
class FrameReader {
public:
    using Read = bool (*)(void *, unsigned, uint64_t) noexcept;
    static constexpr unsigned capacity = 4;

    FrameReader(void *context, Read read) : context_(context), read_(read),
        worker_([this] { run(); }) {}
    FrameReader(const FrameReader &) = delete;
    FrameReader &operator=(const FrameReader &) = delete;
    ~FrameReader() {
        {
            std::lock_guard<std::mutex> guard(lock_);
            closing_ = true;
        }
        ready_.notify_one();
        worker_.join();
    }

    bool submit(unsigned slot, uint64_t ticket) {
        {
            std::lock_guard<std::mutex> guard(lock_);
            if (!read_ || failed_ || slot >= capacity || slots_[slot] ||
                ticket <= last_ || count_ == capacity) return false;
            last_ = slots_[slot] = ticket;
            order_[(head_ + count_) % capacity] = slot;
            ++count_;
        }
        ready_.notify_one();
        return true;
    }

    bool wait(unsigned slot, uint64_t ticket) {
        std::unique_lock<std::mutex> guard(lock_);
        if (slot >= capacity || !ticket || slots_[slot] != ticket) return false;
        done_.wait(guard, [&] { return failed_ || completed_ >= ticket; });
        if (failed_) return false;
        slots_[slot] = 0;
        return true;
    }

private:
    void run() {
        std::unique_lock<std::mutex> guard(lock_);
        for (;;) {
            ready_.wait(guard, [&] { return count_ || closing_; });
            if (!count_) return;
            const auto slot = order_[head_];
            const auto ticket = slots_[slot];
            head_ = (head_ + 1) % capacity;
            --count_;
            guard.unlock();
            const bool ok = read_(context_, slot, ticket);
            guard.lock();
            if (ok) completed_ = ticket;
            else failed_ = true;
            done_.notify_one();
            if (!ok) return;
        }
    }

    void *context_;
    Read read_;
    std::mutex lock_;
    std::condition_variable ready_, done_;
    unsigned order_[capacity]{}, head_ = 0, count_ = 0;
    uint64_t slots_[capacity]{}, last_ = 0, completed_ = 0;
    bool closing_ = false, failed_ = false;
    std::thread worker_;
};
}
