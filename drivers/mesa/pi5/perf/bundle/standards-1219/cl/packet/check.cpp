// SPDX-License-Identifier: MIT
// Standalone CPU regression. Both launch snippets, the selector and the guard
// are verbatim extracts. Only their data dependencies are represented here.
#include <cstdint>
#include <cstdio>
#include "v3d_csd.h"
#include "v3d_csd_sg.cpp"
#define MIN2(a,b) ((a) < (b) ? (a) : (b))
#define DIV_ROUND_UP(a,b) (((a) + (b) - 1) / (b))

struct v3d_device_info { unsigned qpu_count, ver, rev; };
struct v3d_compute_prog_data {
    struct { bool has_control_barrier; unsigned threads; } base;
    bool can_use_supergroups;
};
struct v3d_uncompiled_shader { bool cl_kernel; };
struct Screen { v3d_device_info devinfo; };
struct Context {
    Screen *screen;
    struct { const v3d_uncompiled_shader *bind_compute; } prog;
    struct { const int *guarded_control; } patches;
};
struct Packet { uint32_t cfg[5]; };

#include "chooser.inc"
#include "guard.inc"

static Packet launch(bool after, Context *v3d, const int *info,
                     const v3d_compute_prog_data *compute, uint32_t num_wgs,
                     uint32_t wg_size) {
    Packet submit{};
    if (after) {
#include "candidate.inc"
    } else {
#include "pristine.inc"
    }
    return submit;
}

int main() {
    Screen screen{{12, 71, 10}};
    int grid{};
    unsigned checked = 0, changed = 0, examples = 0;
    for (unsigned n = 1; n <= 256; ++n)
    for (unsigned threads : {2u, 4u})
    for (unsigned count : {1u, 2u, 7u, 15u, 16u, 17u, 1111u})
    for (unsigned state = 0; state != 16; ++state) {
        const bool cl = state & 1, barrier = state & 2;
        const bool allowed = state & 4, guarded = state & 8;
        v3d_uncompiled_shader kernel{cl};
        Context ctx{&screen, {&kernel}, {guarded ? &grid : nullptr}};
        v3d_compute_prog_data prog{{barrier, threads}, allowed};
        auto old = launch(false, &ctx, &grid, &prog, count, n);
        auto now = launch(true, &ctx, &grid, &prog, count, n);
        const bool different = old.cfg[3] != now.cfg[3] || old.cfg[4] != now.cfg[4];
        const bool isolate = !allowed || (barrier && (cl || guarded));
        const unsigned batches = (n + 15) / 16;
        const unsigned isolated = ((batches - 1) << 12) | 0x100 | (n & 255);
        if ((different && !(allowed && barrier && cl && !guarded)) ||
            (isolate && (now.cfg[3] != isolated || now.cfg[4] != count * batches))) {
            std::fprintf(stderr, "mismatch width=%u groups=%u threads=%u state=%u cfg=%x,%u\n",
                         n, count, threads, state, now.cfg[3], now.cfg[4]);
            return 1;
        }
        if (state == 7 && count == 1111 && threads == 4 &&
            (n == 9 || n == 19 || n == 39)) {
            const unsigned encoded = (old.cfg[3] >> 8) & 15;
            const unsigned groups = encoded ? encoded : 16;
            if (groups != (n == 39 ? 9u : 16u) || !different)
                return 2;
            std::printf("width=%u packed=%u -> 1 batches=%u -> %u\n",
                        n, groups, old.cfg[4], now.cfg[4]);
            ++examples;
        }
        changed += different;
        ++checked;
    }
    std::printf("checked=%u changed=%u examples=%u\n", checked, changed, examples);
    return checked == 57344 && examples == 3 ? 0 : 3;
}
