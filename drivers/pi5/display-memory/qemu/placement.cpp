// Diskless AArch64 QEMU test init only. No device, firmware or disk access.
// Freestanding startup against the r26 guest's glibc without a host sysroot.
#if !defined(__aarch64__) || !defined(__linux__)
#error Build for AArch64 Linux
#endif
extern "C" {
int __libc_start_main(int (*)(int, char **, char **), int, char **, void *,
                      void *, void *, void *);
int main(int, char **, char **);
[[noreturn]] void start_c(unsigned long *sp) {
  __libc_start_main(main, sp[0], (char **)(sp + 1), nullptr, nullptr, nullptr,
                    sp);
  __builtin_trap();
}
int getpid();
int setgid(unsigned int);
int setuid(unsigned int);
int fork();
int waitpid(int, int *, int);
[[noreturn]] void _exit(int);
int execve(const char *, const char *const *, const char *const *);
int printf(const char *, ...);
int fflush(void *);
int reboot(int);
int mount(const char *, const char *, const char *, unsigned long,
          const void *);
int mkdir(const char *, unsigned int);
int open(const char *, int, ...);
long write(int, const void *, unsigned long);
long read(int, void *, unsigned long);
int close(int);
char *strstr(const char *, const char *);
int strcmp(const char *, const char *);
long strtol(const char *, char **, int);
long syscall(long, ...);
void *mmap(void *, unsigned long, int, int, int, long);
int madvise(void *, unsigned long, int);
}
asm(".global _start\n_start:\nmov x0, sp\nb start_c\n");

namespace {
constexpr long GetPolicy = 236, SetPolicy = 237;
constexpr int Interleave = 3, AddressNode = 3, HugePage = 14;
constexpr unsigned long Stock = 0xff, Client = 0xfe;
constexpr int Pages = 28672, PageSize = 4096;

long free_kib() {
  char data[4096]{};
  int fd = open("/proc/meminfo", 0);
  if (fd < 0)
    return -1;
  long n = read(fd, data, sizeof(data) - 1);
  close(fd);
  auto p = strstr(data, "CmaFree:");
  auto total = strstr(data, "CmaTotal:");
  if (n <= 0 || !p || !total || strtol(total + 9, nullptr, 10) != 65536)
    return -1;
  return strtol(p + 8, nullptr, 10);
}
bool read_policy(unsigned long expected) {
  unsigned long got = 0;
  int policy = -1;
  if (syscall(GetPolicy, &policy, &got, 64ul, nullptr, 0))
    return false;
  printf("expected=%lx effective=%lx policy=%d\n", expected, got, policy);
  return policy == Interleave && got == expected;
}
bool measure(bool restricted) {
  if (!read_policy(restricted ? Client : Stock))
    return false;
  long before = free_kib();
  constexpr unsigned long size = Pages * PageSize;
  // Private anonymous mapping, read and write, large pages requested.
  auto buf = static_cast<volatile char *>(mmap(nullptr, size, 3, 0x22, -1, 0));
  if (buf == (void *)-1 || madvise((void *)buf, size, HugePage))
    return false;
  int per[8]{};
  for (int i = 0; i < Pages; i++) {
    auto p = buf + PageSize * i;
    *p = 42;
    int node = -1;
    if (syscall(GetPolicy, &node, nullptr, 0ul, p, AddressNode) || node < 0 ||
        node > 7)
      return false;
    ++per[node];
  }
  long after = free_kib();
  printf("client=%d before_KiB=%ld after_KiB=%ld pages", restricted, before,
         after);
  for (int n : per)
    printf(" %d", n);
  printf("\n");
  if (before <= 0 || after <= 0)
    return false;
  for (int i = 0; i < 8; i++)
    if (per[i] != (restricted ? (i == 0 ? 0 : Pages / 7) : Pages / 8))
      return false;
  // Require actual pressure on both controls. Tolerate 256 KiB of VM noise.
  return restricted ? after >= before - 256 : before - after >= 8192;
}
template <unsigned long N> bool put(const char *path, const char (&str)[N]) {
  int fd = open(path, 1);
  if (fd < 0)
    return false;
  long n = write(fd, str, N - 1);
  return close(fd) == 0 && n == long(N - 1);
}
bool verify(bool restricted) {
  int pid = fork();
  if (!pid) {
    const char *args[] = {"/guard", "--check-client", nullptr};
    const char *env[] = {nullptr};
    execve(args[0], args, env);
    _exit(127);
  }
  int status = -1;
  return pid > 0 && waitpid(pid, &status, 0) == pid &&
         status == (restricted ? 0 : 256);
}
bool launch_client(bool restricted) {
  const int pid = fork();
  if (!pid) {
    const char *args[] = {"/client", restricted ? "client" : "stock", nullptr};
    const char *env[] = {nullptr};
    if (setgid(1000) || setuid(1000))
      _exit(4);
    execve(args[0], args, env);
    _exit(127);
  }
  int status = -1;
  return pid > 0 && waitpid(pid, &status, 0) == pid && status == 0;
}
using Sample = bool (*)(bool);
bool trial(bool restricted, Sample sample) {
  int child = fork();
  if (!child) {
    if (restricted && !put("/cg/test/cgroup.procs", "0"))
      _exit(2);
    bool ok = verify(restricted) && sample(restricted);
    fflush(nullptr);
    _exit(ok ? 0 : 3);
  }
  int result = -1;
  return child > 0 && waitpid(child, &result, 0) == child && result == 0;
}
bool run(Sample sample) {
  // r26 forced interleave acknowledges this change but leaves all nodes
  // enabled.
  unsigned long requested = Client;
  if (syscall(SetPolicy, Interleave, &requested, 64ul) || !read_policy(Stock))
    return false;
  fflush(nullptr);
  return mkdir("/proc", 0755) == 0 &&
         mount("none", "/proc", "proc", 0, nullptr) == 0 &&
         mount("none", "/sys", "sysfs", 0, nullptr) == 0 &&
         mkdir("/cg", 0755) == 0 &&
         mount("none", "/cg", "cgroup2", 0, nullptr) == 0 &&
         put("/cg/cgroup.subtree_control", "+cpuset") &&
         mkdir("/cg/test", 0755) == 0 && put("/cg/test/cpuset.mems", "1-7") &&
         trial(false, sample) && trial(true, sample) && trial(false, sample);
}
} // namespace
int main(int argc, char **argv, char **) {
  if (getpid() != 1 || argc != 2)
    return 2;
  const bool client = !strcmp(argv[1], "--qemu-r26-client");
  if (!client && strcmp(argv[1], "--qemu-r26-placement"))
    return 2;
  printf("PLACEMENT_%s\n", run(client ? launch_client : measure) ? "PASS" : "FAIL");
  fflush(nullptr);
  reboot(0x4321fedc);
  return 1;
}
