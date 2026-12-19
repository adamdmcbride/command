// Run once per installed ICD in an isolated ARM64 Linux test root.
#include <dlfcn.h>
#include <vulkan/vulkan.h>

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace fs = std::filesystem;

int main(int argc, char **argv) try {
    const std::string name = argc == 2 ? argv[1] : "";
    if (name != "radeon" && name != "intel" && name != "nouveau")
        throw std::runtime_error("expected radeon, intel or nouveau");

    const fs::path root = "/opt/command-os/mesa-egpu";
    const auto json = root / "share/vulkan/icd.d" / (name + "_icd.aarch64.json");
    const auto library = root / "lib" / ("libvulkan_" + name + ".so");
    if (!fs::is_regular_file(json) || !fs::is_regular_file(library))
        throw std::runtime_error("missing staged manifest or library");

    for (const auto *key : {"VK_ADD_DRIVER_FILES", "VK_LOADER_DRIVERS_SELECT",
                            "VK_LOADER_DRIVERS_DISABLE", "DRI_PRIME", "MESA_VK_DEVICE_SELECT",
                            "MESA_VK_DEVICE_SELECT_FORCE_DEFAULT_DEVICE"})
        unsetenv(key);
    for (const auto *key : {"VK_DRIVER_FILES", "VK_ICD_FILENAMES"})
        if (setenv(key, json.c_str(), 1))
            throw std::runtime_error("could not select ICD");

    // Some Rust ICDs stay resident after dlclose. Start with the loader alone.
    if (dlopen(library.c_str(), RTLD_NOLOAD | RTLD_NOW))
        throw std::runtime_error("provider already resident before loader test");

    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.apiVersion = VK_API_VERSION_1_2;
    VkInstanceCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    info.pApplicationInfo = &app;
    VkInstance instance{};
    VkResult result = vkCreateInstance(&info, nullptr, &instance);
    if (result != VK_SUCCESS)
        throw std::runtime_error("vkCreateInstance returned " + std::to_string(result));
    // Require that the selected library was loaded, then resolve its imports.
    void *loaded = dlopen(library.c_str(), RTLD_NOLOAD | RTLD_NOW);
    if (!loaded) {
        vkDestroyInstance(instance, nullptr);
        throw std::runtime_error("loader did not retain selected ICD");
    }
    const auto entry = dlsym(loaded, "vk_icdGetInstanceProcAddr");
    uint32_t count = 0;
    result = vkEnumeratePhysicalDevices(instance, &count, nullptr);
    vkDestroyInstance(instance, nullptr);
    dlclose(loaded);
    if (!entry)
        throw std::runtime_error("missing Vulkan ICD entry point");
    // A loader can return INITIALIZATION_FAILED when no devices are available.
    // Preserve the exact result. Instance creation alone is the tested contract.
    std::cout << "EGPU_INSTANCE_OK " << name << " enumeration=" << result
              << " count=" << count << '\n';
    return 0;
} catch (const std::exception &error) {
    std::cerr << "EGPU_INSTANCE_FAIL " << error.what() << '\n';
    return 1;
}
