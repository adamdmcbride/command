#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <unistd.h>

#if !defined(__aarch64__) || !defined(__AARCH64EL__)
#error For the Command OS r26 arm64 userspace only
#endif
namespace {
constexpr unsigned int arm64_set_unalign_atomic = 0x46455849;
constexpr char kernel[] = "7.4.0-rc6-command-pi5-r26";

bool platform() {
    utsname u{};
    return uname(&u) == 0 && !strcmp(u.release, kernel) && !strcmp(u.machine, "aarch64")
        && getuid() == 1000 && geteuid() == 1000 && getgid() == getegid()
        && getpid() == syscall(SYS_gettid);
}

bool blocked() {
    if (prctl(PR_GET_NO_NEW_PRIVS, 0UL, 0UL, 0UL, 0UL) != 1 ||
        prctl(PR_GET_SECCOMP, 0UL, 0UL, 0UL, 0UL) != SECCOMP_MODE_FILTER)
        return false;
    // Even clearing the option must now report that this feature is unavailable.
    return prctl(arm64_set_unalign_atomic, 0UL, 0UL, 0UL, 0UL) == -1 && errno == EINVAL;
}

bool opt_out() {
    // Run at the start of this single-threaded executable, before the emulator.
    // This also clears inherited flags. On r26 an unsuccessful clear is fatal.
    if (prctl(arm64_set_unalign_atomic, 0UL, 0UL, 0UL, 0UL) != 0 ||
        prctl(PR_SET_NO_NEW_PRIVS, 1UL, 0UL, 0UL, 0UL) != 0)
        return false;
    sock_filter filter[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, arch)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_AARCH64, 0, 4),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, nr)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, SYS_prctl, 0, 2),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, args[0])),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, arm64_set_unalign_atomic, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EINVAL)
    };
    sock_fprog program{static_cast<unsigned short>(sizeof filter / sizeof *filter), filter};
    return syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, 0, &program) == 0 && blocked();
}
}

int main(int argc, char** argv) {
    if (!platform()) {
        fputs("FEX_COMPAT_REFUSED platform or user\n", stderr);
        return 78;
    }
    if (argc == 2 && !strcmp(argv[1], "--check-inherited")) {
        if (!blocked()) return 78;
        puts("FEX_COMPAT_INHERITED");
        return 0;
    }
    bool check = argc == 2 && !strcmp(argv[1], "--self-test");
    if (!check && !(argc >= 3 && !strcmp(argv[1], "--") && argv[2][0] == '/')) return 64;
    if (!opt_out()) {
        fputs("FEX_COMPAT_REFUSED r26 opt-out failed\n", stderr);
        return 78;
    }
    if (check) {
        puts("FEX_COMPAT_SELF_OK");
        return 0;
    }
    fprintf(stderr, "FEX_COMPAT_APPLIED pid=%ld\n", static_cast<long>(getpid()));
    execv(argv[2], &argv[2]);
    perror("FEX_COMPAT_EXEC");
    return 126;
}
