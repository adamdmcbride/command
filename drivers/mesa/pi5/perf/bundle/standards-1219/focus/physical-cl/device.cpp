// SPDX-License-Identifier: MIT
// Only for a separately reviewed, isolated ARM64 Linux run with a trusted parent.
#if defined(REFERENCE) || defined(COMMAND_EGL_TRACE_ONLY)
#error This client has no trace or software mode.
#endif
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <array>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <sys/statvfs.h>
#include <unistd.h>
#define VOTE_STAMPS 10
#include "linux_probe.hpp"

namespace {
[[noreturn]] void stop(int line, cl_int rc = 0) {
    std::fprintf(stderr, "CL31_REFUSED line=%d rc=%d\n", line, rc);
    std::fflush(stderr);
    std::_Exit(2);
}
#define REQUIRE(expr) do { if (!(expr)) stop(__LINE__); } while (0)
#define CHECK(expr) do { cl_int status_ = (expr); if (status_ != CL_SUCCESS) stop(__LINE__, status_); } while (0)

constexpr char root[] = "/run/command-cl31";
constexpr char driver[] = "/run/command-cl31/driver.so";
constexpr char manifest[] = "/run/command-cl31/rusticl.icd";
constexpr char executable[] = "/run/command-cl31/device";

void environment() {
    for (char **item = environ; *item; ++item) {
        const std::string_view entry(*item);
        const auto key = entry.substr(0, entry.find('='));
        if (entry == "RUSTICL_ENABLE=v3d" || entry == "OCL_ICD_VENDORS=/run/command-cl31" ||
            entry == "MESA_SHADER_CACHE_DISABLE=true" ||
            entry == "LD_LIBRARY_PATH=/usr/lib/llvm-19/lib") continue;
        for (auto prefix : {"LD_", "RUSTICL_", "MESA_", "GALLIUM_", "LIBGL_", "DRI_",
                            "V3D_", "OCL_", "OPENCL_", "DRM_", "CL_CONFIG_", "CL_LAYER",
                            "LIBCLC_", "CLOVER_", "POCL_"})
            REQUIRE(key.find(prefix) != 0);
    }
    REQUIRE(getenv("OCL_ICD_VENDORS") && !strcmp(getenv("OCL_ICD_VENDORS"), root));
    REQUIRE(getenv("RUSTICL_ENABLE") && !strcmp(getenv("RUSTICL_ENABLE"), "v3d"));
    REQUIRE(getenv("MESA_SHADER_CACHE_DISABLE") && !strcmp(getenv("MESA_SHADER_CACHE_DISABLE"), "true"));
}

bool same(const struct stat &a, const struct stat &b) {
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino && a.st_size == b.st_size;
}
void sealed(bool loaded) {
    struct stat s{};
    struct statvfs v{};
    REQUIRE(!lstat("/run", &s) && S_ISDIR(s.st_mode));
    REQUIRE(!lstat(root, &s) && S_ISDIR(s.st_mode) && !(s.st_mode & 0222));
    REQUIRE(!statvfs(root, &v) && (v.f_flag & ST_RDONLY));
    static struct stat pins[3]{};
    const char *paths[] = {executable, manifest, driver};
    for (unsigned i = 0; i != 3; ++i) {
        REQUIRE(!lstat(paths[i], &s) && S_ISREG(s.st_mode) && s.st_uid == 1000 &&
                (s.st_mode & 07777) == (i ? 0444u : 0555u) && s.st_size > 0);
        REQUIRE(!statvfs(paths[i], &v) && (v.f_flag & ST_RDONLY) && !(v.f_flag & ST_NOEXEC));
        if (loaded) REQUIRE(same(s, pins[i]));
        else pins[i] = s;
    }
    REQUIRE(!stat("/proc/self/exe", &s) && same(s, pins[0]));
    std::ifstream icd(manifest);
    std::string line;
    REQUIRE(pins[1].st_size == static_cast<off_t>(sizeof driver) &&
            std::getline(icd, line) && line == driver && icd.peek() == EOF && !icd.bad());
    std::ifstream maps("/proc/self/maps");
    bool found = false;
    while (std::getline(maps, line)) {
        REQUIRE(line.find("shim") == std::string::npos && line.find("swrast") == std::string::npos);
        char perm[5]{};
        unsigned maj = 0, min = 0;
        unsigned long long inode = 0;
        int at = 0;
        if (sscanf(line.c_str(), "%*s %4s %*s %x:%x %llu %n", perm, &maj, &min, &inode, &at) == 4 &&
            !strcmp(perm, "r-xp") && at > 0 && !strcmp(driver, line.c_str() + at)) {
            REQUIRE(major(pins[2].st_dev) == maj && minor(pins[2].st_dev) == min && pins[2].st_ino == inode);
            found = true;
        }
    }
    REQUIRE(maps.eof() && !maps.bad() && found == loaded);
}

template<class T> T field(cl_device_id d, cl_device_info key) {
    T value{};
    size_t bytes{};
    CHECK(clGetDeviceInfo(d, key, sizeof value, &value, &bytes));
    REQUIRE(bytes == sizeof value);
    return value;
}
cl_device_id identify() {
    cl_platform_id p{};
    cl_device_id d{};
    cl_uint count{};
    CHECK(clGetPlatformIDs(1, &p, &count));
    REQUIRE(count == 1 && p);
    auto platform = [p](cl_platform_info key) {
        char text[256]{};
        CHECK(clGetPlatformInfo(p, key, sizeof text, text, nullptr));
        return std::string(text);
    };
    REQUIRE(platform(CL_PLATFORM_NAME) == "rusticl" && platform(CL_PLATFORM_VENDOR) == "Mesa/X.org" &&
            platform(CL_PLATFORM_PROFILE) == "FULL_PROFILE" && platform(CL_PLATFORM_VERSION).find("OpenCL 3.1 ") == 0);
    CHECK(clGetDeviceIDs(p, CL_DEVICE_TYPE_ALL, 1, &d, &count));
    REQUIRE(count == 1 && d && field<cl_platform_id>(d, CL_DEVICE_PLATFORM) == p);
    auto device = [d](cl_device_info key) {
        char text[256]{};
        CHECK(clGetDeviceInfo(d, key, sizeof text, text, nullptr));
        return std::string(text);
    };
    REQUIRE(field<cl_device_type>(d, CL_DEVICE_TYPE) == CL_DEVICE_TYPE_GPU &&
            field<cl_uint>(d, CL_DEVICE_VENDOR_ID) == 0x14e4 && device(CL_DEVICE_VENDOR) == "Broadcom" &&
            device(CL_DEVICE_NAME) == "V3D 7.1.10.2" && device(CL_DEVICE_PROFILE) == "FULL_PROFILE" &&
            device(CL_DEVICE_VERSION).find("OpenCL 3.1 ") == 0 &&
            field<cl_bool>(d, CL_DEVICE_AVAILABLE) && field<cl_bool>(d, CL_DEVICE_COMPILER_AVAILABLE) &&
            (field<cl_device_device_enqueue_capabilities>(d, CL_DEVICE_DEVICE_ENQUEUE_CAPABILITIES) & CL_DEVICE_QUEUE_SUPPORTED));
    sealed(true);
    return d;
}

// Use the same single-client rule as the reset guard. Compare CSD time on this DRM file only.
struct Accounting { reset78::U client, ns; };
Accounting account() {
    reset78::Failure why;
    auto c = reset78::snapshot(why);
    REQUIRE(c && reset78::live(*c, why));
    std::ifstream info("/proc/thread-self/fdinfo/" + std::to_string(c->fd));
    std::string line;
    std::optional<reset78::U> ns;
    while (std::getline(info, line)) {
        constexpr std::string_view key = "drm-engine-csd:";
        std::string_view value(line);
        if (value.find(key) != 0) continue;
        value.remove_prefix(key.size());
        auto start = value.find_first_not_of(" \t");
        REQUIRE(!ns && start != value.npos);
        value.remove_prefix(start);
        reset78::U ticks{};
        const char *end = value.data() + value.size();
        auto result = std::from_chars(value.data(), end, ticks);
        REQUIRE(result.ec == std::errc{} && std::string_view(result.ptr, end - result.ptr) == " ns");
        ns = ticks;
    }
    REQUIRE(info.eof() && !info.bad() && ns && reset78::live(*c, why));
    return {c->number, *ns};
}

void queues(cl_context ctx, cl_device_id d) {
    constexpr cl_queue_properties ooo = CL_QUEUE_OUT_OF_ORDER_EXEC_MODE_ENABLE;
    constexpr cl_queue_properties dev = ooo | CL_QUEUE_ON_DEVICE;
    const cl_queue_properties modes[]{0, ooo, dev, dev | CL_QUEUE_ON_DEVICE_DEFAULT};
    for (auto flags : modes) {
        const cl_queue_properties props[]{CL_QUEUE_PROPERTIES, flags, 0};
        cl_int err{};
        auto q = clCreateCommandQueueWithProperties(ctx, d, props, &err);
        CHECK(err);
        REQUIRE(q);
        CHECK(clRetainCommandQueue(q));
        const cl_int expected = (flags & CL_QUEUE_ON_DEVICE) ? CL_INVALID_COMMAND_QUEUE : CL_SUCCESS;
        for (unsigned i = 0; i < 2; ++i) {
            cl_command_queue_properties actual{};
            CHECK(clGetCommandQueueInfo(q, CL_QUEUE_PROPERTIES, sizeof actual, &actual, nullptr));
            REQUIRE(actual == flags);
            const auto flush = clFlush(q);
            const auto finish = clFinish(q);
            REQUIRE(std::printf("CL31_QUEUE flags=%u round=%u flush=%d finish=%d\n",
                                unsigned(flags), i, flush, finish) > 0);
            REQUIRE(flush == expected && finish == expected);
            CHECK(clReleaseCommandQueue(q));
        }
    }
}

constexpr char source[] = R"CLC(
kernel void tagged(global uint *out, uint stamp) {
    uint i = (uint)get_global_id(0);
    out[4 + i] = (stamp << 24) | (i << 8) | ((i * 37u + stamp) & 255u);
}
)CLC";

void compute(cl_context ctx, cl_device_id d) {
    constexpr size_t global = 64, local = 16;
    constexpr cl_uint sentinel = 0xa5a5a5a5u;
    std::array<cl_uint, global + 8> row{};
    row.fill(sentinel);
    cl_int err{};
    auto q = clCreateCommandQueueWithProperties(ctx, d, nullptr, &err);
    CHECK(err);
    const char *src = source;
    auto program = clCreateProgramWithSource(ctx, 1, &src, nullptr, &err);
    CHECK(err);
    CHECK(clBuildProgram(program, 1, &d, "-cl-std=CL3.0", nullptr, nullptr));
    auto kernel = clCreateKernel(program, "tagged", &err);
    CHECK(err);
    auto output = clCreateBuffer(ctx, CL_MEM_READ_WRITE | CL_MEM_COPY_HOST_PTR, sizeof row, row.data(), &err);
    CHECK(err);
    CHECK(clSetKernelArg(kernel, 0, sizeof output, &output));
    CHECK(clFinish(q));
    sealed(true);
    const auto before = account();
    REQUIRE(std::printf("CL31_READY rusticl=3.1 device=V3D_7.1.10.2 client=%llu csd_ns=%llu\n",
                        static_cast<unsigned long long>(before.client), static_cast<unsigned long long>(before.ns)) > 0);
    REQUIRE(!sleep(2));
    reset78::Guard guard;
    for (cl_uint stamp = 1; stamp <= reset78::draws; ++stamp) {
        CHECK(clSetKernelArg(kernel, 1, sizeof stamp, &stamp));
        sealed(true);
        REQUIRE(reset78::check(guard, stamp, reset78::Stage::before));
        cl_event done{};
        CHECK(clEnqueueNDRangeKernel(q, kernel, 1, nullptr, &global, &local, 0, nullptr, &done));
        REQUIRE(done);
        CHECK(clFlush(q));
        CHECK(clWaitForEvents(1, &done));
        CHECK(clFinish(q));
        REQUIRE(reset78::check(guard, stamp, reset78::Stage::finished));
        cl_int status{};
        CHECK(clGetEventInfo(done, CL_EVENT_COMMAND_EXECUTION_STATUS, sizeof status, &status, nullptr));
        REQUIRE(status == CL_COMPLETE);
        row.fill(0);
        CHECK(clEnqueueReadBuffer(q, output, CL_TRUE, 0, sizeof row, row.data(), 1, &done, nullptr));
        REQUIRE(reset78::check(guard, stamp, reset78::Stage::readback));
        CHECK(clReleaseEvent(done));
        for (unsigned j = 0; j < row.size(); ++j) {
            const unsigned i = j - 4;
            const cl_uint expected = i < global ? stamp * 16777216u + i * 256u + (37u * i + stamp) % 256u : sentinel;
            REQUIRE(row[j] == expected);
        }
        REQUIRE(std::printf("CL31_ROW stamp=%u values=64 guards=8\n", stamp) > 0);
    }
    CHECK(clFinish(q));
    const auto after = account();
    REQUIRE(after.client == before.client && after.ns > before.ns);
    REQUIRE(std::printf("CL31_OBSERVE client=%llu csd_ns=%llu\n",
                        static_cast<unsigned long long>(after.client), static_cast<unsigned long long>(after.ns)) > 0);
    REQUIRE(!sleep(2));
    sealed(true);
    REQUIRE(reset78::check(guard, reset78::draws, reset78::Stage::closed) && guard.complete());
    CHECK(clReleaseMemObject(output));
    CHECK(clReleaseKernel(kernel));
    CHECK(clReleaseProgram(program));
    CHECK(clReleaseCommandQueue(q));
}
}

int main(int argc, char **) {
    struct stat node{};
    if (argc != 1 || lstat("/dev/dri/renderD128", &node) || !S_ISCHR(node.st_mode) ||
        node.st_rdev != makedev(226, 128) || getuid() != 1000 || geteuid() != getuid() ||
        getgid() != 1000 || getegid() != getgid()) return 64;
    alarm(45);
    REQUIRE(!setvbuf(stdout, nullptr, _IOLBF, 0));
    environment();
    sealed(false);
    auto d = identify();
    cl_int err{};
    auto ctx = clCreateContext(nullptr, 1, &d, nullptr, nullptr, &err);
    CHECK(err);
    queues(ctx, d);
    compute(ctx, d);
    CHECK(clReleaseContext(ctx));
    REQUIRE(std::puts("CL31_PASS queues=4 dispatches=10 values=640 guards=80 resets=31") >= 0);
    REQUIRE(!std::fflush(stdout));
    return 0;
}
