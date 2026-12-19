// SPDX-License-Identifier: BSD-2-Clause
#include "import-lease.hpp"
#include "surface.hpp"
#include <assert.h>
#include <stdio.h>

int main(void) {
    xe::ImportLease import;
    xe::Backing b{41,1ull<<34,16384000,10240};
    assert(!import.attach(b,1601));
    assert(!import.attach({41,UINT64_MAX,8192,4096},2));
    for (uint64_t n=UINT32_MAX; n<UINT32_MAX+1000ull; ++n) {
        assert(import.attach(b,1600));
        assert(!import.begin({41,b.base+4096,b.size,b.stride},n,false));
        assert(!import.begin({41,b.base,b.size-1,b.stride},n,false));
        assert(!import.begin(b,n,true));
        assert(import.begin(b,n,false));
        assert(!import.detach() && !import.release(n,false));
        assert(!import.complete(n,false) && !import.complete(n-1,true));
        assert(import.complete(n,true) && !import.complete(n,true));
        assert(!import.detach() && !import.begin(b,n+1,false));
        assert(!import.release(n,true) && !import.release(n-1,false));
        assert(import.release(n,false) && !import.release(n,false));
        assert(!import.begin(b,n,false) && import.detach());
        b.base+=4096;
    }
    puts("PASS 1000 imported buffer cycles including remapping, late fences and stale releases");
    XeLease leases[3] = {};
    for (uint64_t n = 0; n < 120000; ++n) {
        XeLease *s = &leases[n % 3];
        uint64_t seq = n + UINT32_MAX;
        assert(!xeAcquire(s, seq, true));
        assert(xeAcquire(s, seq, false));
        assert(!xeAcquire(s, seq + 1, false));
        assert(!xeRetire(s, seq - 1, false, true));
        assert(!xeRetire(s, seq, false, false));
        assert(!xeRetire(s, seq, true, true));
        assert(!xeRetire(s, seq, true, false));
        assert(!xeRetire(s, seq, false, true));
        assert(!xeRetire(s, seq - 3, false, false));
        assert(xeRetire(s, seq, false, false));
        assert(!xeRetire(s, seq, false, false));
    }
    puts("PASS 120000 lease cycles including busy, unobserved, current, stale and duplicate");
}
