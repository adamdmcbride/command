// SPDX-License-Identifier: MIT
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstdint>

struct v3dv_bo { unsigned handle; };
struct v3dv_job {
    std::array<bool, 256> seen{};
    unsigned calls = 0;
};
static void v3dv_job_add_bo(v3dv_job *job, v3dv_bo *bo) {
    if (!bo || bo->handle >= job->seen.size()) std::abort();
    job->seen[bo->handle] = true;
    ++job->calls;
}
#include "v3dv_uniform_bos.hpp"

int main() {
    std::array<v3dv_bo, 256> pool{};
    for (unsigned i = 0; i < pool.size(); ++i) pool[i].handle = i;
    uint32_t seed = 19;
    unsigned checks = 0;
    for (unsigned run = 0; run < 512; ++run) {
        v3dv_job job;
        std::array<bool, 256> expected{};
        UniformBuffers tracked(&job);
        for (unsigned i = 0; i < 512; ++i) {
            seed = seed * 1664525u + 1013904223u;
            unsigned slot = (seed >> 16) % (1 + run % 256);
            auto *bo = (seed & 16) ? &pool[slot] : nullptr;
            if (bo) expected[slot] = true;
            switch ((seed >> 8) & 3) {
            case 0: tracked.uniform(bo); break;
            case 1: tracked.storage(bo); break;
            case 2: tracked.texture(bo); break;
            case 3: tracked.state(bo); break;
            }
            if (expected != job.seen) return 1;
            ++checks;
        }
    }
    v3dv_job repeat;
    UniformBuffers hot(&repeat);
    for (unsigned i=0;i<1024;++i) {
        hot.texture(&pool[0]); hot.state(&pool[1]);
        hot.uniform(&pool[2]); hot.storage(&pool[3]);
    }
    if (repeat.calls != 4) return 2;
    std::printf("COVERAGE_OK checks=%u repeated_calls=%u cache_bytes=%zu\n",
                checks, repeat.calls, sizeof(hot));
}
