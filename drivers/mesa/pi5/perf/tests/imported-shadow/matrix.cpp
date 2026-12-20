// SPDX-License-Identifier: MIT
// Differential replay of the actual cache predicates with independent dirty bits.
#include <cstdint>
#include <cstdio>
extern "C" void v3d_external_epoch_bump(uint64_t *);
extern "C" bool v3d_shadow_needs_copy(bool, uint64_t, uint64_t, uint64_t *, uint64_t *, uint64_t *, uint64_t *);
struct View {
    uint64_t writes = 0, seen_screen = 0, seen_buffer = 0;
    bool dirty = true;
};
int main() {
    constexpr unsigned length = 7, cases = 1u << (3*length);
    uint64_t checks = 0, copies = 0, excess = 0, missing = 0;
    for (unsigned seq = 0; seq < cases; ++seq) {
        View cache[3];
        uint64_t epoch = UINT64_MAX - 1, content[2] = {UINT64_MAX, 0}, writes[2] = {1,1};
        for (unsigned k=0; k<length; ++k) {
            unsigned op = (seq >> (k*3)) & 7;
            if (op < 3) {
                View &v = cache[op];
                unsigned b = op == 2;
                bool copy = v3d_shadow_needs_copy(b,v.writes,writes[b],&epoch,
                                                  &content[b],&v.seen_screen,&v.seen_buffer);
                ++checks;
                copies += copy;
                excess += copy && !v.dirty;
                missing += !copy && v.dirty;
                if (copy) v.writes = writes[b];
                v.dirty = false;
            } else if (op == 3) {
                v3d_external_epoch_bump(&epoch);
                cache[0].dirty = cache[1].dirty = true;
            } else {
                unsigned b = op & 1;
                if (op < 6) ++writes[b];
                else v3d_external_epoch_bump(&content[b]);
                if (b) cache[2].dirty = true;
                else cache[0].dirty = cache[1].dirty = true;
            }
        }
    }
    std::printf("MATRIX sequences=%u decisions=%llu copies=%llu missing=%llu excess=%llu\n",
                cases,(unsigned long long)checks,(unsigned long long)copies,
                (unsigned long long)missing,(unsigned long long)excess);
    return missing || excess || checks != cases * length * 3u / 8u;
}
