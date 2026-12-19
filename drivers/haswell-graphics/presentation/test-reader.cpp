// SPDX-License-Identifier: BSD-2-Clause
#include "frame-reader.hpp"
#include <cassert>
#include <cstdio>

struct Fixture {
    uint64_t expected[4]{}, last = 0;
    static bool read(void *obj, unsigned slot, uint64_t id) noexcept {
        auto &f = *static_cast<Fixture *>(obj);
        if ((id & 31) == 0) std::this_thread::yield();
        if (id <= f.last || f.expected[slot] != id) return false;
        f.last = id;
        return true;
    }
};

int main() {
    Fixture f;
    const uint64_t start = UINT32_MAX - 2;
    {
        xe::FrameReader worker(&f, Fixture::read);
        assert(!worker.wait(0,0) && !worker.submit(4,1) && !worker.submit(0,0));
        for (unsigned n = 0; n < 24000; ++n) {
            unsigned i = n%4;
            if (n >= 4) {
                assert(!worker.wait(i,start+n-3));
                assert(worker.wait(i,start+n-4));
                assert(!worker.wait(i,start+n-4));
                assert(!worker.submit(i,start+n-4));
            }
            f.expected[i] = start+n;
            assert(worker.submit(i,start+n));
            assert(!worker.submit(i,start+n+1));
        }
    }
    assert(f.last == start+23999);
    xe::FrameReader failing(&f, Fixture::read);
    assert(failing.submit(0,1) && !failing.wait(0,1));
    assert(!failing.submit(1,2) && !failing.wait(0,1));
    puts("PASS 24000 ordered handoffs, 64-bit tickets, busy slots, shutdown and failed reader");
}
