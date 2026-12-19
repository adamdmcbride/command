// SPDX-License-Identifier: MIT
// Linux lab supervisor for one foreground process. Never touch other clients,
// clocks or fan controls. Temperatures are package readings in millidegrees C.
#include "thermal_pacing.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#ifdef __linux__
#include <csignal>
#include <sys/prctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

enum class Action { run, cool, abortRun };
static Action decide(bool paused, int mc, bool ready, int pauses = 0) {
    if (!ready || mc < 1000)
        return Action::abortRun;
    // Reject a sustained hot run even if each individual stop succeeds.
    if (mc >= 85000 || (mc >= 81000 && !paused && pauses >= 3))
        return Action::abortRun;
    if (mc >= 81000 || (paused && mc > 74000))
        return Action::cool;
    return Action::run;
}
static bool testPacing() {
    command_pacing::Controller c;
    auto window = [&](int peak, unsigned expected) {
        if (c.update(peak)) return false;
        for (unsigned i = 1; i < 39; ++i)
            if (c.update(68000)) return false;
        return c.update(68000) && c.extra == expected;
    };
    for (int i = 0; i < 4; ++i)
        if (!window(70000, 70)) return false;
    if (!window(75000, 65) || !window(76000, 63) || !window(77000, 63) ||
        !window(78000, 68) || !window(79000, 78) || !window(80000, 90) ||
        !window(81000, 90))
        return false;
    for (int i = 85; i >= 0; i -= 5)
        if (!window(69000, unsigned(i))) return false;
    if (!window(76000, 0)) return false;
    c = command_pacing::Controller(true);
    for (int i = 0; i < 4; ++i)
        if (!window(67000, 200)) return false;
    if (!window(70000, 188) || !window(71000, 183) || !window(74000, 183) ||
        !window(76000, 188) || !window(77000, 208) || !window(79000, 250) ||
        !window(81000, 250)) return false;
    for (int i = 238; i > 0; i -= 12)
        if (!window(68000, unsigned(i))) return false;
    if (!window(68000, 0) || !window(68000, 0)) return false;
#ifdef __linux__
    int fd = memfd_create("pace-test", 0);
    unsigned delay = 0;
    uint32_t invalid = 3;
    bool ok = fd >= 3 && !command_pacing::readDelay(fd, delay) &&
              command_pacing::publish(fd, 90) && command_pacing::readDelay(fd, delay) &&
              delay == 90 && !command_pacing::publish(fd, 91) &&
              !command_pacing::readDelay(fd, delay, true) &&
              command_pacing::publish(fd, 250, true) && !command_pacing::readDelay(fd, delay) &&
              command_pacing::readDelay(fd, delay, true) && delay == 250 &&
              !command_pacing::publish(fd, 251, true) &&
              pwrite(fd, &invalid, sizeof(invalid), 0) == sizeof(invalid) &&
              !command_pacing::readDelay(fd, delay);
    if (fd >= 0) close(fd);
    return ok;
#else
    return true;
#endif
}
static bool test() {
    using A = Action;
    return decide(false, 80999, true) == A::run && decide(false, 81000, true) == A::cool &&
           decide(true, 74001, true) == A::cool && decide(true, 74000, true) == A::run &&
           decide(false, 81000, true, 2) == A::cool && decide(true, 82000, true, 3) == A::cool &&
           decide(false, 81000, true, 3) == A::abortRun && decide(false, 85000, true) == A::abortRun &&
           decide(true, 90000, true) == A::abortRun && decide(false, -1, true) == A::abortRun &&
           decide(false, 67000, false) == A::abortRun && decide(true, 67000, false) == A::abortRun;
}
#ifdef __linux__
static int number(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;
    int n = -1;
    char extra;
    bool ok = fscanf(f, "%d %c", &n, &extra) == 1 && !ferror(f);
    fclose(f);
    return ok ? n : -1;
}
static bool ready(int argc, char **argv) {
    if (number(argv[2]) != 1)
        return false;
    for (int i = 3; i < argc; i++) {
        struct stat st{};
        if (!lstat(argv[i], &st) || errno != ENOENT)
            return false;
    }
    return true;
}
static int run(int argc, char **argv) {
    using namespace std::chrono;
    int sep = 3;
    while (sep < argc && strcmp(argv[sep], "--"))
        sep++;
    if (sep + 1 >= argc) {
        fprintf(stderr, "thermal-run TEMP AC [STOP_FILE ...] -- COMMAND [ARG ...]\n");
        return 2;
    }
    auto start = steady_clock::now();
    int peak = number(argv[1]);
    if (peak > 73000 || decide(false, peak, ready(sep, argv)) != Action::run)
        return 3;
    const char *option = std::getenv("COMMAND_QUERY_RAMP");
    command_pacing::Controller pacing(option && !strcmp(option, "1"));
    int feedback = -1;
    const char *adaptive = std::getenv("COMMAND_QUERY_ADAPTIVE");
    if (adaptive && !strcmp(adaptive, "1")) {
        feedback = memfd_create("command-pacing", 0);
        if (feedback < 3 || !command_pacing::publish(feedback, pacing.extra, pacing.ramp))
            return 7;
        if (pacing.ramp) fprintf(stderr, "pace_ramp initial_ms=%u ceiling_ms=%u\n", pacing.extra, pacing.ceiling());
        char fd[24];
        snprintf(fd, sizeof(fd), "%d", feedback);
        if (setenv("COMMAND_QUERY_PACING_FD", fd, 1))
            return 7;
    }
    auto parent = getpid();
    pid_t pid = fork();
    if (pid < 0)
        return 4;
    if (!pid) {
        if (prctl(PR_SET_PDEATHSIG, SIGKILL) || getppid() != parent)
            _exit(125);
        execvp(argv[sep + 1], argv + sep + 1);
        _exit(127);
    }
    // An unreaped child retains its PID, including during a concurrent exit.
    bool paused = false, aborting = false;
    int count = 0, sleeps = 0, status = 0;
    auto changed = start;
    milliseconds held{};
    while (true) {
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid)
            break;
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return 5;
        }
        auto now = steady_clock::now();
        int t = number(argv[1]);
        peak = std::max(peak, t);
        auto a = decide(paused, t, ready(sep, argv), sleeps);
        if (paused && now - changed > seconds(25))
            a = Action::abortRun;
        if (feedback >= 0 && a != Action::abortRun) {
            int high = std::max(pacing.high, t);
            if (pacing.update(t)) {
                if (!command_pacing::publish(feedback, pacing.extra, pacing.ramp))
                    a = Action::abortRun;
                fprintf(stderr, "pace_window n=%u peak_mc=%d extra_ms=%u\n",
                        pacing.windows, high, pacing.extra);
            }
        }
        bool freeze = a == Action::cool;
        if (count++ % 20 == 0 || paused != freeze || a == Action::abortRun)
            fprintf(stderr, "sample ms=%lld mc=%d paused=%d abort=%d\n",
                    (long long)duration_cast<milliseconds>(now - start).count(), t,
                    int(freeze), int(a == Action::abortRun));
        if (a == Action::abortRun || (paused != freeze && kill(pid, freeze ? SIGSTOP : SIGCONT))) {
            aborting = true;
            kill(pid, SIGKILL);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
            break;
        }
        if (paused != freeze) {
            if (freeze)
                sleeps++;
            else
                held += duration_cast<milliseconds>(now - changed);
            changed = now;
            paused = freeze;
        }
        std::this_thread::sleep_for(milliseconds(50));
    }
    int rc = aborting ? 6 : WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
    fprintf(stderr, "thermal_end samples=%d peak_mc=%d pauses=%d held_ms=%lld rc=%d\n",
            count, peak, sleeps, (long long)held.count(), rc);
    return rc;
}
#endif
int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--test-pacing"))
        return testPacing() ? 0 : 1;
    if (argc == 2 && !strcmp(argv[1], "--self-test"))
        return test() ? 0 : 1;
#ifdef __linux__
    return run(argc, argv);
#else
    return 2;
#endif
}
