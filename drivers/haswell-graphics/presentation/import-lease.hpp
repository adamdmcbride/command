// SPDX-License-Identifier: BSD-2-Clause
#pragma once
#include <stdint.h>
namespace xe {
// Single-threaded lease for one externally owned GPU allocation. Object and
// backing storage must remain retained until detached, including on error.
struct Backing {
    uint64_t id, base, size, stride;
    bool matches(Backing b) const {
        return id == b.id && base == b.base && size == b.size && stride == b.stride;
    }
};
class ImportLease {
    enum class State { Detached, Ready, Writing, Reading };
    State state = State::Detached;
    Backing backing{};
    uint64_t last = 0;
public:
    ImportLease() = default;
    ImportLease(const ImportLease &) = delete;
    ImportLease &operator=(const ImportLease &) = delete;
    bool attach(Backing b, uint64_t rows) {
        if (state != State::Detached || !b.id || !b.base || !b.stride || !rows ||
            rows > b.size / b.stride || b.size-1 > UINT64_MAX-b.base) return false;
        backing = b;
        state = State::Ready;
        return true;
    }
    bool begin(Backing b,uint64_t ticket,bool busy) {
        if (state != State::Ready || !backing.matches(b) || busy || ticket<=last) return false;
        last = ticket;
        state = State::Writing;
        return true;
    }
    bool complete(uint64_t ticket,bool fenceSignaled) {
        if (state != State::Writing || ticket!=last || !fenceSignaled) return false;
        state = State::Reading;
        return true;
    }
    bool release(uint64_t ticket,bool busy) {
        if (state != State::Reading || ticket!=last || busy) return false;
        state = State::Ready;
        return true;
    }
    bool detach() {
        if (state != State::Ready) return false;
        backing = {};
        state = State::Detached;
        // Preserve the serial across reattachment to reject late events.
        return true;
    }
};
}
