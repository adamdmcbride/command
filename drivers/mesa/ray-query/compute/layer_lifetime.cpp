// SPDX-License-Identifier: MIT
// No Vulkan instance or device is required. A broken unload may only fault
// when libc runs exit callbacks after main returns.
#include <cstdio>
#include <dlfcn.h>

int main(int argc, char **argv) {
    if (argc != 2) return 2;
    for (int i = 0; i < 2; ++i) {
        void *module = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
        if (!module || !dlsym(module, "vkNegotiateLoaderLayerInterfaceVersion")) {
            std::fprintf(stderr, "Loading layer failed: %s\n", dlerror());
            return 1;
        }
        if (dlclose(module) != 0) {
            std::fprintf(stderr, "Closing layer failed: %s\n", dlerror());
            return 1;
        }
    }
    std::puts("Layer loaded and closed twice");
    std::fflush(stdout);
    return 0;
}
