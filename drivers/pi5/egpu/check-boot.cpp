// PID 1 for a diskless QEMU virt guest only. No block devices or display.
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>

static bool load(const char* name) {
    const pid_t child = fork();
    if (child < 0) return false;
    if (!child) {
        execl("/bin/busybox", "modprobe", name, nullptr);
        _exit(127);
    }
    int status = 0;
    if (waitpid(child, &status, 0) != child || status != 0) return false;
    std::ifstream state(std::string("/sys/module/") + name + "/initstate");
    std::string value;
    state >> value;
    std::printf("EGPU_MODULE %s %s\n", name, value.c_str());
    return value == "live";
}

int main() {
    if (getpid() != 1) return 64;
    utsname kernel{};
    bool ok = uname(&kernel) == 0 &&
        std::strcmp(kernel.release, "7.4.0-rc6-command-pi5-r26-egpu-test") == 0 &&
        mount("proc", "/proc", "proc", 0, nullptr) == 0 &&
        mount("sysfs", "/sys", "sysfs", 0, nullptr) == 0;
    std::string enforced;
    std::ifstream("/sys/module/module/parameters/sig_enforce") >> enforced;
    std::printf("EGPU_BOOT %s enforcement=%s\n", kernel.release, enforced.c_str());
    if (ok && enforced == "Y") {
        for (const char* name : {"amdgpu", "radeon", "nouveau", "xe", "snd_hda_intel",
                                "snd_hda_codec_atihdmi", "snd_hda_codec_intelhdmi",
                                "snd_hda_codec_nvhdmi"})
            if (!load(name)) ok = false;
    } else {
        ok = false;
    }
    std::string tainted;
    std::ifstream("/proc/sys/kernel/tainted") >> tainted;
    std::printf("EGPU_TAINT %s\nEGPU_BOOT_%s\n", tainted.c_str(),
                ok && tainted == "0" ? "PASS" : "FAIL");
    std::fflush(nullptr);
    reboot(RB_POWER_OFF);
    return 1;
}
