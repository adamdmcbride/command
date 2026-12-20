// SPDX-License-Identifier: MIT
// Linux no-device Rusticl recording only. No output mapping or readback.
#define CL_TARGET_OPENCL_VERSION 300
#include <CL/cl.h>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <link.h>
#include <string>
#include <thread>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <sys/wait.h>

namespace {
[[noreturn]] void fail(const char *reason, int code = 0) {
    std::fprintf(stderr, "CLSIM_REFUSED %s code=%d\n", reason, code);
    std::exit(2);
}
#define CHECK(expr) do { cl_int rc = (expr); if (rc != CL_SUCCESS) fail(#expr, rc); } while (0)

void shim_only() {
    // Bypass the shim's emulated stat entries when checking the real namespace.
    struct stat st{};
    if (syscall(SYS_newfstatat, AT_FDCWD, "/dev/dri", &st, AT_SYMLINK_NOFOLLOW) != -1 ||
        errno != ENOENT) fail("physical DRM namespace present or unknown");
    const char *preload = std::getenv("LD_PRELOAD"), *icd = std::getenv("OCL_ICD_VENDORS");
    const char *driver = std::getenv("RUSTICL_ENABLE");
    if (!preload || *preload != '/' || std::strpbrk(preload, " :\t\n") ||
        std::strcmp(std::strrchr(preload, '/') + 1, "libv3d_noop_drm_shim.so") ||
        !icd || *icd != '/' || !driver || std::strcmp(driver, "v3d") ||
        std::getenv("RUSTICL_CL_VERSION") || std::getenv("RUSTICL_DEVICE_TYPE") ||
        std::getenv("OCL_ICD_FILENAMES")) fail("shim and private V3D ICD required");
    if (!dl_iterate_phdr([](dl_phdr_info *lib, size_t, void *) {
            return int(lib->dlpi_name && !std::strcmp(lib->dlpi_name, std::getenv("LD_PRELOAD")));
        }, nullptr)) fail("shim not mapped");
}
std::string platform(cl_platform_id p, cl_platform_info key) {
    char buf[512]{};
    CHECK(clGetPlatformInfo(p, key, sizeof buf, buf, nullptr));
    return buf;
}
std::string device(cl_device_id d, cl_device_info key) {
    char buf[512]{};
    CHECK(clGetDeviceInfo(d, key, sizeof buf, buf, nullptr));
    return buf;
}
template<class T> T field(cl_device_id d, cl_device_info key) {
    T out{};
    CHECK(clGetDeviceInfo(d, key, sizeof out, &out, nullptr));
    return out;
}
constexpr char source[] = R"CLC(
kernel void ac(const global int4 *src, global int4 *dst, local int4 *loc, int per) {
    size_t start = get_group_id(0) * per;
    event_t e = async_work_group_copy(loc, src + start, per, 0);
    wait_group_events(1, &e);
    e = async_work_group_copy(dst + start, loc, per, 0);
    wait_group_events(1, &e);
}
kernel void bc(const global int4 *src, global int4 *dst, local int4 *loc, int per) {
    size_t start = get_group_id(0) * per;
    for (int i = get_local_id(0); i < per; i += get_local_size(0))
        loc[i] = src[start + i];
    barrier(CLK_LOCAL_MEM_FENCE);
    for (int i = get_local_id(0); i < per; i += get_local_size(0))
        dst[start + i] = loc[per - 1 - i];
}
kernel void plain(const global int4 *src, global int4 *dst) {
    size_t i = get_global_id(0);
    dst[i] = src[i];
}
)CLC";

void dependency_probe(cl_context ctx, cl_device_id d, bool control) {
    constexpr cl_int wait_error = CL_EXEC_STATUS_ERROR_FOR_EVENTS_IN_WAIT_LIST;
    const cl_int before = control ? wait_error : CL_SUCCESS;
    const cl_command_type types[]{CL_COMMAND_MARKER, CL_COMMAND_BARRIER, CL_COMMAND_WRITE_BUFFER};
    const char *names[]{"marker", "barrier", "write"};
    unsigned accepted = 0, failed = 0;
    cl_int err = CL_SUCCESS;
    cl_uint value = 123;
    auto buffer = clCreateBuffer(ctx, CL_MEM_READ_WRITE, sizeof(value), nullptr, &err);
    CHECK(err);
    for (unsigned kind = 0; kind < 3; ++kind) {
        for (bool early : {true, false}) {
            // A failed command can leave its own queue unusable.
            auto q = clCreateCommandQueueWithProperties(ctx, d, nullptr, &err);
            CHECK(err);
            auto good = clCreateUserEvent(ctx, &err);
            CHECK(err);
            auto bad = clCreateUserEvent(ctx, &err);
            CHECK(err);
            CHECK(clSetUserEventStatus(good, CL_COMPLETE));
            CHECK(clWaitForEvents(1, &good));
            cl_event deps[]{good, bad};
            if (clEnqueueMarkerWithWaitList(q, 1, nullptr, nullptr) != CL_INVALID_EVENT_WAIT_LIST)
                fail("malformed wait list");
            const cl_int negative = -77 - static_cast<cl_int>(kind);
            if (early) CHECK(clSetUserEventStatus(bad, negative));
            cl_event out{};
            if (kind == 0)
                err = clEnqueueMarkerWithWaitList(q, 2, deps, &out);
            else if (kind == 1)
                err = clEnqueueBarrierWithWaitList(q, 2, deps, &out);
            else
                err = clEnqueueWriteBuffer(q, buffer, CL_FALSE, 0, sizeof(value),
                                           &value, 2, deps, &out);
            if (err != (early ? before : CL_SUCCESS)) fail("enqueue", err);
            if (!early) {
                CHECK(clFlush(q));
                CHECK(clSetUserEventStatus(bad, negative));
            }
            if (clSetUserEventStatus(bad, CL_COMPLETE) != CL_INVALID_OPERATION)
                fail("reset failed user event");
            if (clWaitForEvents(2, deps) != wait_error) fail("dependency wait");
            cl_int status = 0;
            if (err == CL_SUCCESS) {
                if (!out) fail("missing dependent event");
                ++accepted;
                CHECK(clFlush(q));
                if (clWaitForEvents(1, &out) != wait_error) fail("dependent wait");
                CHECK(clGetEventInfo(out, CL_EVENT_COMMAND_EXECUTION_STATUS,
                                     sizeof(status), &status, nullptr));
                cl_command_type type{};
                CHECK(clGetEventInfo(out, CL_EVENT_COMMAND_TYPE, sizeof(type), &type, nullptr));
                if (status != negative || type != types[kind]) fail("dependent status", status);
                ++failed;
                CHECK(clReleaseEvent(out));
            } else if (out) {
                fail("event on rejected enqueue");
            }
            std::fprintf(stderr, "CLSIM_DEPENDENCY_CASE %s %s enqueue=%d status=%d\n",
                         names[kind], early ? "before" : "after", err, status);
            CHECK(clReleaseEvent(good));
            CHECK(clReleaseEvent(bad));
            CHECK(clReleaseCommandQueue(q));
        }
    }
    // A blocking write must keep its synchronous wait-list error.
    auto q = clCreateCommandQueueWithProperties(ctx, d, nullptr, &err);
    CHECK(err);
    auto dep = clCreateUserEvent(ctx, &err);
    CHECK(err);
    CHECK(clSetUserEventStatus(dep, -80));
    err = clEnqueueWriteBuffer(q, buffer, CL_TRUE, 0, sizeof(value), &value, 1, &dep, nullptr);
    if (err != wait_error) fail("blocking dependency", err);
    CHECK(clReleaseEvent(dep));
    CHECK(clReleaseCommandQueue(q));
    CHECK(clReleaseMemObject(buffer));
    if (accepted != (control ? 3u : 6u) || failed != accepted) fail("dependency counts");
    std::printf("CLSIM_DEPENDENCY mode=%s before=%d after=0 accepted=%u failed=%u blocking=-14 readbacks=0\n",
                control ? "control" : "guarded", before, accepted, failed);
}

struct Notice {
    std::atomic<cl_event> event{nullptr};
    std::atomic<cl_int> status{CL_QUEUED};
    std::atomic<unsigned> calls{0};
};
void CL_CALLBACK record_notice(cl_event event, cl_int status, void *data) {
    auto &n = *static_cast<Notice *>(data);
    n.event.store(event);
    n.status.store(status);
    ++n.calls;
}

struct Reentry {
    Notice first, nested;
    std::atomic<cl_int> observed{CL_QUEUED};
    std::atomic<cl_int> registered{CL_INVALID_OPERATION};
};

void CL_CALLBACK observe_terminal(cl_event event, cl_int status, void *data) {
    auto &r = *static_cast<Reentry *>(data);
    cl_int actual = CL_QUEUED;
    if (clGetEventInfo(event, CL_EVENT_COMMAND_EXECUTION_STATUS, sizeof(actual),
                       &actual, nullptr) == CL_SUCCESS)
        r.observed.store(actual);
    r.registered.store(clSetEventCallback(event, CL_COMPLETE, record_notice, &r.nested));
    record_notice(event, status, &r.first);
}

void reentry_probe(cl_context ctx) {
    constexpr unsigned count = 4096;
    unsigned callbacks = 0;
    for (unsigned i = 0; i < count; ++i) {
        cl_int err = 0;
        auto event = clCreateUserEvent(ctx, &err);
        CHECK(err);
        const cl_int terminal = (i & 1) ? -77 : CL_COMPLETE;
        Notice submitted, late[3];
        Reentry r;
        auto verify = [&](const Notice &n, cl_int status) {
            for (unsigned spin = 0; !n.calls.load() && spin < 2000; ++spin)
                usleep(1000);
            if (n.calls.load() != 1 || n.event.load() != event || n.status.load() != status)
                fail("user event notification", n.status.load());
            ++callbacks;
        };
        CHECK(clSetEventCallback(event, CL_SUBMITTED, record_notice, &submitted));
        verify(submitted, CL_SUBMITTED);
        CHECK(clSetEventCallback(event, CL_COMPLETE, observe_terminal, &r));
        if (clSetUserEventStatus(event, CL_RUNNING) != CL_INVALID_VALUE ||
            r.first.calls.load() || r.nested.calls.load()) fail("premature completion");
        CHECK(clSetUserEventStatus(event, terminal));
        if (clSetUserEventStatus(event, terminal ? CL_COMPLETE : -77) != CL_INVALID_OPERATION)
            fail("repeated completion");
        const cl_int wait = clWaitForEvents(1, &event);
        if (wait != (terminal ? CL_EXEC_STATUS_ERROR_FOR_EVENTS_IN_WAIT_LIST : CL_SUCCESS))
            fail("user wait", wait);
        verify(r.first, terminal);
        if (r.observed.load() != terminal || r.registered.load() != CL_SUCCESS)
            fail("callback reentry", r.observed.load());
        verify(r.nested, terminal);
        for (cl_int requested : {CL_SUBMITTED, CL_RUNNING, CL_COMPLETE}) {
            CHECK(clSetEventCallback(event, requested, record_notice, &late[requested]));
            verify(late[requested], terminal ? terminal : requested);
        }
        cl_ulong time = 0;
        if (clGetEventProfilingInfo(event, CL_PROFILING_COMMAND_END, sizeof(time),
                                    &time, nullptr) != CL_PROFILING_INFO_NOT_AVAILABLE)
            fail("user event timing");
        CHECK(clReleaseEvent(event));
    }
    std::printf("CLSIM_REENTRY cases=%u callbacks=%u waits=%u readbacks=0\n",
                count, callbacks, count);
}

void race_probe(cl_context ctx, bool control) {
    // Two setters contend for each new user event. Start both from a
    // single publication, without assuming which terminal state will win.
    constexpr unsigned count = 65536;
    struct alignas(64) Gate { std::atomic<unsigned> round{0}; };
    Gate ready[2], go;
    static cl_event events[count];
    static Notice notices[count];
    static cl_int rc[2][count];
    auto status = [](unsigned side, unsigned round) -> cl_int {
        return side ? -91 : (round % 2 ? -92 : CL_COMPLETE);
    };
    for (unsigned i = 0; i < count; ++i) {
        cl_int err{};
        events[i] = clCreateUserEvent(ctx, &err);
        CHECK(err);
        if (clSetUserEventStatus(events[i], CL_RUNNING) != CL_INVALID_VALUE)
            fail("invalid transition accepted");
        CHECK(clSetEventCallback(events[i], CL_COMPLETE, record_notice, &notices[i]));
    }
    auto await_round = [](Gate &gate, unsigned round) {
        unsigned spin = 0;
        while (gate.round.load(std::memory_order_acquire) < round) {
            if (!(++spin % 512)) std::this_thread::yield();
        }
    };
    auto setter = [&](unsigned side) {
        for (unsigned i = 0; i < count; ++i) {
            const auto terminal = status(side, i);
            ready[side].round.store(i + 1, std::memory_order_release);
            await_round(go, i + 1);
            rc[side][i] = clSetUserEventStatus(events[i], terminal);
        }
    };
    std::thread first(setter, 0u), second(setter, 1u);
    for (unsigned i = 0; i < count; ++i) {
        await_round(ready[0], i + 1);
        await_round(ready[1], i + 1);
        go.round.store(i + 1, std::memory_order_release);
    }
    first.join();
    second.join();
    unsigned dual = 0, split = 0;
    for (unsigned i = 0; i < count; ++i) {
        const auto a = rc[0][i], b = rc[1][i];
        if ((a != CL_SUCCESS && a != CL_INVALID_OPERATION) ||
            (b != CL_SUCCESS && b != CL_INVALID_OPERATION) || (a && b))
            fail("unexpected setter response");
        cl_int final_status{};
        CHECK(clGetEventInfo(events[i], CL_EVENT_COMMAND_EXECUTION_STATUS,
                             sizeof(final_status), &final_status, nullptr));
        const auto &n = notices[i];
        for (unsigned spin = 0; !n.calls.load() && spin < 2000; ++spin) usleep(1000);
        if (n.event.load() != events[i] || n.calls.load() != 1)
            fail("user callback count");
        const auto callback_status = n.status.load();
        auto matches_setter = [&](cl_int value) {
            return (!a && value == status(0, i)) || (!b && value == status(1, i));
        };
        if (!matches_setter(final_status) || !matches_setter(callback_status))
            fail("terminal status differs from successful setters");
        dual += !a && !b;
        split += callback_status != final_status;
        if (clWaitForEvents(1, &events[i]) !=
            (final_status < 0 ? CL_EXEC_STATUS_ERROR_FOR_EVENTS_IN_WAIT_LIST : CL_SUCCESS))
            fail("user event wait");
        if (clSetUserEventStatus(events[i], -93) != CL_INVALID_OPERATION)
            fail("second terminal status accepted");
        CHECK(clReleaseEvent(events[i]));
    }
    std::fprintf(stderr, "CLSIM_RACE_CASE dual=%u split=%u\n", dual, split);
    if (control ? dual == 0 : dual || split) fail("unexpected concurrent completion result");
    std::printf("CLSIM_RACE mode=%s cases=%u calls=%u callbacks=%u waits=%u readbacks=0\n",
                control ? "control" : "guarded", count, 2 * count, count, count);
}

void blocking_probe(cl_context ctx, cl_device_id d, bool control) {
    constexpr cl_int wait_error = CL_EXEC_STATUS_ERROR_FOR_EVENTS_IN_WAIT_LIST;
    static Notice notices[16];
    unsigned cases = 0, exposed = 0;
    auto get_status = [](cl_event e) {
        cl_int status{};
        CHECK(clGetEventInfo(e, CL_EVENT_COMMAND_EXECUTION_STATUS, sizeof(status), &status, nullptr));
        return status;
    };
    cl_int err = CL_SUCCESS;
    auto buffer = clCreateBuffer(ctx, CL_MEM_READ_WRITE, sizeof(cl_uint), nullptr, &err);
    CHECK(err);
    for (bool write : {false, true}) {
        for (bool cross : {false, true}) {
            for (bool pending : {false, true}) {
                auto q = clCreateCommandQueueWithProperties(ctx, d, nullptr, &err);
                CHECK(err);
                auto producer = cross ? clCreateCommandQueueWithProperties(ctx, d, nullptr, &err) : q;
                CHECK(err);
                auto gate = clCreateUserEvent(ctx, &err);
                CHECK(err);
                const cl_int negative = -81 - static_cast<cl_int>(cases);
                cl_event marker{};
                if (!pending) CHECK(clSetUserEventStatus(gate, negative));
                CHECK(clEnqueueMarkerWithWaitList(producer, 1, &gate, &marker));
                auto *pair = &notices[2 * cases];
                CHECK(clSetEventCallback(marker, CL_COMPLETE, record_notice, &pair[0]));
                if (pending) {
                    // This Rusticl queue defers the marker until the blocking
                    // enqueue flushes its dependencies, even across queues.
                    CHECK(clSetUserEventStatus(gate, negative));
                    if (get_status(marker) != CL_QUEUED) fail("marker already flushed");
                } else {
                    if (clWaitForEvents(1, &marker) != wait_error || get_status(marker) != negative)
                        fail("pre-failed marker");
                }
                cl_event out{};
                cl_uint value = 0xa55a00ffu;
                if (write)
                    err = clEnqueueWriteBuffer(q, buffer, CL_TRUE, 0, sizeof(value), &value, 1, &marker, &out);
                else
                    err = clEnqueueReadBuffer(q, buffer, CL_TRUE, 0, sizeof(value), &value, 1, &marker, &out);
                if (err != wait_error || value != 0xa55a00ffu) fail("blocking return", err);
                if (clWaitForEvents(1, &marker) != wait_error || get_status(marker) != negative)
                    fail("terminal marker");
                CHECK(clSetEventCallback(marker, CL_COMPLETE, record_notice, &pair[1]));
                for (unsigned n = 0; n < 2; ++n) {
                    auto &notice = pair[n];
                    for (unsigned i = 0; !notice.calls.load() && i < 2000; ++i) usleep(1000);
                    if (notice.calls.load() != 1 || notice.event.load() != marker ||
                        notice.status.load() != negative) fail("marker callback", notice.status.load());
                }
                const bool returned = out != nullptr;
                if (returned != (control && pending)) fail("unexpected event publication", returned);
                if (returned) {
                    // The matched input Rusticl exports a real Arc even on error.
                    // Verify it and release its extra reference in the control.
                    cl_command_type type{};
                    CHECK(clGetEventInfo(out, CL_EVENT_COMMAND_TYPE, sizeof(type), &type, nullptr));
                    if (type != (write ? CL_COMMAND_WRITE_BUFFER : CL_COMMAND_READ_BUFFER) ||
                        get_status(out) != negative) fail("unexpected exported command");
                    CHECK(clReleaseEvent(out));
                    ++exposed;
                }
                std::fprintf(stderr, "CLSIM_BLOCKING_CASE %s %s %s status=%d rc=%d exposed=%d\n",
                             write ? "write" : "read", cross ? "cross" : "same",
                             pending ? "pending" : "failed", negative, err, int(returned));
                CHECK(clReleaseEvent(marker));
                CHECK(clReleaseEvent(gate));
                if (cross) CHECK(clReleaseCommandQueue(producer));
                CHECK(clReleaseCommandQueue(q));
                ++cases;
            }
        }
    }
    for (auto &n : notices) if (n.calls.load() != 1) fail("marker callback count");
    CHECK(clReleaseMemObject(buffer));
    if (cases != 8 || exposed != (control ? 4u : 0u)) fail("blocking counts");
    std::printf("CLSIM_BLOCKING mode=%s cases=%u waits=-14 exposed=%u callbacks=16 readbacks=0\n",
                control ? "control" : "guarded", cases, exposed);
}

void callback_probe(cl_context ctx, cl_command_queue q, cl_kernel k, cl_mem input,
                    size_t global, size_t local, bool control) {
    // A waiter can wake before the worker invokes the callback. Keep the
    // records alive and wait for publication outside the callback.
    static Notice notices[7];
    auto arm = [&](unsigned slot, cl_event e, cl_int stage = CL_COMPLETE) {
        CHECK(clSetEventCallback(e, stage, record_notice, &notices[slot]));
    };
    auto verify = [&](unsigned slot, cl_event e, cl_int expected) {
        auto &n = notices[slot];
        for (unsigned i = 0; !n.calls.load() && i < 2000; ++i) usleep(1000);
        const auto status = n.status.load();
        std::fprintf(stderr, "CLSIM_CALLBACK_CASE slot=%u calls=%u status=%d\n",
                     slot, n.calls.load(), status);
        if (n.calls.load() != 1 || n.event.load() != e || status != expected)
            fail("callback delivery", status);
    };
    cl_int err = CL_SUCCESS;
    // Success preserves the requested stage even after completion.
    auto ok = clCreateUserEvent(ctx, &err);
    CHECK(err);
    arm(0, ok);
    CHECK(clSetUserEventStatus(ok, CL_COMPLETE));
    CHECK(clWaitForEvents(1, &ok));
    arm(1, ok);
    arm(2, ok, CL_SUBMITTED);
    verify(0, ok, CL_COMPLETE);
    verify(1, ok, CL_COMPLETE);
    verify(2, ok, CL_SUBMITTED);
    CHECK(clReleaseEvent(ok));

    // A distinct negative status excludes a hard-coded export error.
    auto bad = clCreateUserEvent(ctx, &err);
    CHECK(err);
    arm(3, bad);
    CHECK(clSetUserEventStatus(bad, -77));
    if (clWaitForEvents(1, &bad) != CL_EXEC_STATUS_ERROR_FOR_EVENTS_IN_WAIT_LIST)
        fail("failed user event wait");
    arm(4, bad);
    verify(3, bad, -77);
    verify(4, bad, control ? 0 : -77);
    CHECK(clReleaseEvent(bad));

    CHECK(clFinish(q));
    cl_event e{};
    CHECK(clEnqueueNDRangeKernel(q, k, 1, nullptr, &global, &local, 0, nullptr, &e));
    arm(5, e);
    CHECK(clFlush(q));
    if (clWaitForEvents(1, &e) != CL_EXEC_STATUS_ERROR_FOR_EVENTS_IN_WAIT_LIST)
        fail("failed fence wait");
    cl_int status = CL_COMPLETE;
    CHECK(clGetEventInfo(e, CL_EVENT_COMMAND_EXECUTION_STATUS, sizeof(status), &status, nullptr));
    if (status != CL_OUT_OF_RESOURCES) fail("export error", status);
    arm(6, e);
    verify(5, e, status);
    verify(6, e, control ? 0 : status);
    CHECK(clReleaseEvent(e));
    cl_uint value = 11;
    err = clEnqueueWriteBuffer(q, input, CL_TRUE, 0, sizeof(value), &value, 0, nullptr, nullptr);
    if (err != CL_OUT_OF_RESOURCES) fail("blocking write after export failure", err);
    if (clFinish(q) != CL_OUT_OF_RESOURCES) fail("finish after export failure");
    for (auto &n : notices) if (n.calls.load() != 1) fail("callback repetition");
    std::printf("CLSIM_CALLBACK mode=%s callbacks=7 user_late=%d fence_late=%d blocking=-5 finish=-5 readbacks=0\n",
                control ? "control" : "guarded", notices[4].status.load(), notices[6].status.load());
}

void finish_probe(cl_context ctx, cl_device_id d, cl_command_queue q, cl_kernel k,
                  size_t global, size_t local, bool control) {
    cl_int err = CL_SUCCESS;
    auto peer = clCreateCommandQueueWithProperties(ctx, d, nullptr, &err);
    CHECK(err);
    const cl_int expected = control ? CL_SUCCESS : CL_OUT_OF_RESOURCES;
    unsigned calls = 0;
    auto finish = [&](cl_command_queue queue, const char *label) {
        cl_int rc = clFinish(queue);
        std::fprintf(stderr, "CLSIM_FINISH_CASE %s rc=%d\n", label, rc);
        if (rc != expected) fail(label, rc);
        ++calls;
    };
    auto enqueue = [&](cl_command_queue queue, cl_event *event) {
        CHECK(clEnqueueNDRangeKernel(queue, k, 1, nullptr, &global, &local,
                                     0, nullptr, event));
    };

    CHECK(clFinish(q));
    cl_event event{};
    enqueue(q, &event);
    CHECK(clFlush(q));
    cl_int rc = clWaitForEvents(1, &event);
    if (rc != CL_EXEC_STATUS_ERROR_FOR_EVENTS_IN_WAIT_LIST) fail("event wait", rc);
    cl_int status = CL_COMPLETE;
    CHECK(clGetEventInfo(event, CL_EVENT_COMMAND_EXECUTION_STATUS,
                         sizeof(status), &status, nullptr));
    if (status != CL_OUT_OF_RESOURCES) fail("event status", status);
    finish(q, "retained");

    // This Rusticl build exposes the Arc strong count. Wait for its worker
    // to drop the final internal reference before releasing the client one.
    for (unsigned spin = 0;; ++spin) {
        cl_uint refs = 0;
        CHECK(clGetEventInfo(event, CL_EVENT_REFERENCE_COUNT, sizeof(refs), &refs, nullptr));
        if (refs == 1) break;
        if (!refs || spin >= 2000) fail("event still retained", refs);
        usleep(1000);
    }
    CHECK(clReleaseEvent(event));
    finish(q, "expired");
    finish(q, "repeat");
    enqueue(q, nullptr);
    CHECK(clFlush(q));
    finish(q, "subsequent");

    // The other queue has never submitted work. It must still be clean.
    CHECK(clFlush(peer));
    CHECK(clFinish(peer));
    enqueue(peer, nullptr);
    finish(peer, "no-event");
    CHECK(clReleaseCommandQueue(peer));
    std::printf("CLSIM_FINISH mode=%s finish=%d cases=%u empty=2 wait=-14 event=-5 refs=1 readbacks=0\n",
                control ? "control" : "guarded", expected, calls);
}
}

int main(int argc, char **argv) {
    shim_only();
    // Packet recording is a distinct off-device test. The diagnostic
    // observer stops the child before submission. Reject a completed
    // launch, a timeout, a signal or any other exit in this mode.
    if (argc == 2 && !std::strcmp(argv[1], "--packets")) {
        for (const char *kernel : {"ac", "bc", "plain"}) {
            for (const char *width : {"9", "19", "39"}) {
                const pid_t child = fork();
                if (child < 0) fail("fork", errno);
                if (child == 0) {
                    execl("/proc/self/exe", argv[0], "--one", kernel, width, nullptr);
                    _exit(127);
                }
                int status = 0;
                if (waitpid(child, &status, 0) != child || !WIFEXITED(status) ||
                    WEXITSTATUS(status) != 78) fail("pre-submit capture", status);
                std::fprintf(stderr, "CLSIM_PACKET_END %s %s\n", kernel, width);
            }
        }
        std::puts("CLSIM packets=9 submissions=0 readbacks=0");
        return 0;
    }
    const bool single = argc == 4 && !std::strcmp(argv[1], "--one");
    const bool missing = argc == 2 && !std::strcmp(argv[1], "--missing-fence");
    const bool control = argc == 2 && !std::strcmp(argv[1], "--finish-control");
    const bool finish = control || (argc == 2 && !std::strcmp(argv[1], "--finish-fence"));
    const bool old_callback = argc == 2 && !std::strcmp(argv[1], "--callback-control");
    const bool callback = old_callback || (argc == 2 && !std::strcmp(argv[1], "--callback-fence"));
    const bool old_dep = argc == 2 && !std::strcmp(argv[1], "--dependency-control");
    const bool dependency = old_dep || (argc == 2 && !std::strcmp(argv[1], "--dependency-event"));
    const bool old_block = argc == 2 && !std::strcmp(argv[1], "--blocking-control");
    const bool blocking = old_block || (argc == 2 && !std::strcmp(argv[1], "--blocking-event"));
    const bool old_race = argc == 2 && !std::strcmp(argv[1], "--race-control");
    const bool race = old_race || (argc == 2 && !std::strcmp(argv[1], "--race-event"));
    const bool reentry = argc == 2 && !std::strcmp(argv[1], "--reentry");
    if (argc != 1 && !reentry && !single && !missing && !finish && !callback && !dependency && !blocking && !race) return 2;
    cl_platform_id p{};
    cl_device_id d{};
    cl_uint count = 0;
    CHECK(clGetPlatformIDs(1, &p, &count));
    if (count != 1 || platform(p, CL_PLATFORM_NAME) != "rusticl" ||
        platform(p, CL_PLATFORM_VENDOR) != "Mesa/X.org" ||
        platform(p, CL_PLATFORM_PROFILE) != "FULL_PROFILE" ||
        platform(p, CL_PLATFORM_VERSION).find("OpenCL 3.1 ") != 0)
        fail("platform", count);
    CHECK(clGetDeviceIDs(p, CL_DEVICE_TYPE_ALL, 1, &d, &count));
    if (count != 1 || field<cl_platform_id>(d, CL_DEVICE_PLATFORM) != p) fail("device count", count);
    const auto name = device(d, CL_DEVICE_NAME), vendor = device(d, CL_DEVICE_VENDOR);
    const auto version = device(d, CL_DEVICE_VERSION), profile = device(d, CL_DEVICE_PROFILE);
    const auto id = field<cl_uint>(d, CL_DEVICE_VENDOR_ID);
    const auto type = field<cl_device_type>(d, CL_DEVICE_TYPE);
    std::fprintf(stderr, "CLSIM platform=rusticl profile=FULL_PROFILE device=%s vendor=%s/%x type=%llu version=%s profile=%s\n",
                 name.c_str(), vendor.c_str(), id, (unsigned long long)type, version.c_str(), profile.c_str());
    if (name != "V3D 7.1.10.2" || vendor != "Broadcom" || id != 0x14e4 ||
        !(type & CL_DEVICE_TYPE_GPU) || version.find("OpenCL 3.1 ") != 0 ||
        profile != "FULL_PROFILE" || !field<cl_bool>(d, CL_DEVICE_COMPILER_AVAILABLE) ||
        !field<cl_bool>(d, CL_DEVICE_AVAILABLE)) fail("identity or capabilities");
    cl_int err = 0;
    cl_context ctx = clCreateContext(nullptr, 1, &d, nullptr, nullptr, &err);
    CHECK(err);
    if (reentry || race || blocking || dependency) {
        if (reentry) reentry_probe(ctx);
        else if (race) race_probe(ctx, old_race);
        else if (blocking) blocking_probe(ctx, d, old_block);
        else dependency_probe(ctx, d, old_dep);
        CHECK(clReleaseContext(ctx));
        return 0;
    }
    cl_command_queue q = clCreateCommandQueueWithProperties(ctx, d, nullptr, &err);
    CHECK(err);
    const char *src = source;
    cl_program program = clCreateProgramWithSource(ctx, 1, &src, nullptr, &err);
    CHECK(err);
    err = clBuildProgram(program, 1, &d, "-cl-std=CL3.0", nullptr, nullptr);
    if (err != CL_SUCCESS) {
        char log[8192]{};
        clGetProgramBuildInfo(program, d, CL_PROGRAM_BUILD_LOG, sizeof log, log, nullptr);
        std::fprintf(stderr, "%s\n", log);
        fail("build", err);
    }
    constexpr size_t groups = 1111, bytes = groups * 39 * 13 * sizeof(cl_int4);
    cl_mem input = clCreateBuffer(ctx, CL_MEM_READ_ONLY, bytes, nullptr, &err);
    CHECK(err);
    cl_mem output = clCreateBuffer(ctx, CL_MEM_WRITE_ONLY, bytes, nullptr, &err);
    CHECK(err);
    unsigned rows = 0;
    for (const char *kernel : {"ac", "bc", "plain"}) {
        if (single && std::strcmp(argv[2], kernel)) continue;
        cl_kernel k = clCreateKernel(program, kernel, &err);
        CHECK(err);
        CHECK(clSetKernelArg(k, 0, sizeof input, &input));
        CHECK(clSetKernelArg(k, 1, sizeof output, &output));
        for (size_t local : {9u, 19u, 39u}) {
            if (single && std::to_string(local) != argv[3]) continue;
            const size_t global = groups * local;
            const cl_int per = cl_int(13 * local);
            if (std::strcmp(kernel, "plain")) {
                CHECK(clSetKernelArg(k, 2, per * sizeof(cl_int4), nullptr));
                CHECK(clSetKernelArg(k, 3, sizeof per, &per));
            }
            shim_only();
            if (finish || callback) {
                if (callback) callback_probe(ctx, q, k, input, global, local, old_callback);
                else finish_probe(ctx, d, q, k, global, local, control);
                CHECK(clReleaseKernel(k));
                CHECK(clReleaseMemObject(output));
                CHECK(clReleaseMemObject(input));
                CHECK(clReleaseProgram(program));
                CHECK(clReleaseCommandQueue(q));
                CHECK(clReleaseContext(ctx));
                return 0;
            }
            if (missing) {
                // The no-device provider cannot return a synchronization fd.
                // Test a batch of two and another flush on this same queue.
                for (unsigned count : {2u, 1u}) {
                    cl_event events[2]{};
                    for (unsigned i = 0; i < count; ++i)
                        CHECK(clEnqueueNDRangeKernel(q, k, 1, nullptr, &global, &local, 0, nullptr, &events[i]));
                    CHECK(clFlush(q));
                    cl_int rc = clWaitForEvents(count, events);
                    if (rc != CL_EXEC_STATUS_ERROR_FOR_EVENTS_IN_WAIT_LIST) fail("missing fence wait", rc);
                    for (unsigned i = 0; i < count; ++i) {
                        cl_int status = CL_COMPLETE;
                        CHECK(clGetEventInfo(events[i], CL_EVENT_COMMAND_EXECUTION_STATUS,
                                             sizeof(status), &status, nullptr));
                        if (status != CL_OUT_OF_RESOURCES) fail("missing fence event", status);
                        CHECK(clReleaseEvent(events[i]));
                    }
                }
                CHECK(clReleaseKernel(k));
                CHECK(clReleaseMemObject(output));
                CHECK(clReleaseMemObject(input));
                CHECK(clReleaseProgram(program));
                CHECK(clReleaseCommandQueue(q));
                CHECK(clReleaseContext(ctx));
                std::puts("CLSIM_MISSING_FENCE waits=2 errored_events=3 completed=0");
                return 0;
            }
            std::fprintf(stderr, "CLSIM_BEGIN %s %zu %zu\n", kernel, local, groups);
            CHECK(clEnqueueNDRangeKernel(q, k, 1, nullptr, &global, &local, 0, nullptr, nullptr));
            CHECK(clFinish(q));
            std::fprintf(stderr, "CLSIM_END %s %zu\n", kernel, local);
            ++rows;
        }
        CHECK(clReleaseKernel(k));
    }
    CHECK(clReleaseMemObject(output));
    CHECK(clReleaseMemObject(input));
    CHECK(clReleaseProgram(program));
    CHECK(clReleaseCommandQueue(q));
    CHECK(clReleaseContext(ctx));
    std::printf("CLSIM recorded=%u shim_only=1 readbacks=0\n", rows);
    return rows == 9 ? 0 : 1;
}
