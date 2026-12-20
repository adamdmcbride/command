// SPDX-License-Identifier: MIT
// C++17. Compile once as the loader and once in external_shadow.cpp.
#ifdef SHADOW_LOADER
#include <cstdio>
#include <dlfcn.h>
int main(int argc, char **argv) {
    if (argc != 2) return 2;
    void *so = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!so) { std::fprintf(stderr, "%s\n", dlerror()); return 1; }
    return dlclose(so) != 0;
}
#else
#include <cstdio>
#include <cstdlib>
extern "C" void shadow_op(unsigned, unsigned);
namespace {
constexpr unsigned draw = 0, notify = 1, touch_resource = 2, sync_screen = 3;
unsigned source[5] = {11,22,33,44,55}, cached[6], count[6];
unsigned checks, stale, excess, missing;
bool interrupt_copy;
unsigned backing(unsigned view) { return view == 5 ? 0 : view; }
void check(unsigned i, bool update) {
    unsigned before = count[i], expected = source[backing(i)];
    shadow_op(draw, i);
    ++checks;
    stale += cached[i] != expected;
    missing += count[i] < before + update;
    excess += count[i] > before + update;
}
}
extern "C" void shadow_test_copy(unsigned i) {
    if (i >= 6) std::abort();
    cached[i] = source[backing(i)];
    ++count[i];
    if (interrupt_copy) {
        interrupt_copy = false;
        ++source[backing(i)];
        shadow_op(notify, i);
    }
}
extern "C" void shadow_test_run() {
    for (unsigned i=0; i<6; ++i) check(i,true);
    for (unsigned j=0; j<64; ++j)
        for (unsigned i=0; i<6; ++i) check(i,false);

    // Three separate planes. View 5 imports plane 0 through another resource.
    for (unsigned i=0; i<3; ++i) ++source[i];
    shadow_op(notify,0);
    for (unsigned i=0; i<6; ++i) check(i,i<3 || i==5);
    std::printf("PLANES stale=%u missed=%u surplus=%u\n",stale,missing,excess);

    shadow_op(sync_screen,0);
    for (unsigned i=0; i<6; ++i) check(i,i!=4);
    for (unsigned j=0; j<128; ++j) {
        ++source[0];
        shadow_op(notify,5);
        shadow_op(notify,5);
        check(0,true); check(5,true);
        for (unsigned i=0; i<6; ++i) check(i,false);
    }
    ++source[3];
    shadow_op(touch_resource,3);
    interrupt_copy = true;
    check(3,true);
    check(3,true);
    check(3,false);
    ++source[4];
    shadow_op(touch_resource,4);
    check(4,true); check(4,false);
    std::printf("SHADOW checks=%u stale=%u missed=%u surplus=%u\n",
                checks,stale,missing,excess);
}
#endif
