// sprof: a root-free sampling CPU profiler, loaded with LD_PRELOAD.
// The Mac blocks perf_event_open for users, so this gives every thread its own CPU-time timer
// (timer_create on CLOCK_THREAD_CPUTIME_ID, signal sent to that thread; pthread_create is wrapped so
// driver threads such as Mesa's threaded-context worker are sampled too) and records a call stack per
// sample with glibc backtrace() (unwinds from .eh_frame, no frame pointers needed). At exit it writes the stacks and /proc/self/maps to $SPROF; tools/sprof-report.py turns
// them into self and inclusive time per function with addr2line.
// env: SPROF=<out file> (required), SPROF_US=<sample period in µs, default 200>
#include <dlfcn.h>
#include <execinfo.h>
#include <pthread.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>
#include <ucontext.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <cstring>

namespace {
constexpr int kDepth = 24;
constexpr size_t kMax = 1 << 18;  // samples kept; ~50 s at 200 µs
struct Sample { void *pc[kDepth]; int n; int tid; };
Sample *g_samples;
std::atomic<size_t> g_count{0};
std::atomic<size_t> g_dropped{0};
std::atomic<bool> g_stop{false};
long g_us = 200;

void arm_this_thread() {
  // Mesa's u_thread_create blocks every signal in its worker threads; let ours through.
  sigset_t prof;
  sigemptyset(&prof);
  sigaddset(&prof, SIGPROF);
  pthread_sigmask(SIG_UNBLOCK, &prof, nullptr);
  struct sigevent ev = {};
  ev.sigev_notify = SIGEV_THREAD_ID;
  ev.sigev_signo = SIGPROF;
  ev._sigev_un._tid = static_cast<int>(syscall(SYS_gettid));
  timer_t t;
  if (timer_create(CLOCK_THREAD_CPUTIME_ID, &ev, &t) != 0) return;
  struct itimerspec it = {{g_us / 1000000, (g_us % 1000000) * 1000}, {g_us / 1000000, (g_us % 1000000) * 1000}};
  timer_settime(t, 0, &it, nullptr);
}

struct Start { void *(*fn)(void *); void *arg; };
void *thread_entry(void *p) {
  Start st = *static_cast<Start *>(p);
  free(p);
  arm_this_thread();
  return st.fn(st.arg);
}

void on_prof(int, siginfo_t *, void *uc) {
  if (g_stop.load(std::memory_order_relaxed)) return;
  size_t i = g_count.fetch_add(1, std::memory_order_relaxed);
  if (i >= kMax) { g_dropped.fetch_add(1, std::memory_order_relaxed); return; }
  Sample &s = g_samples[i];
  s.tid = static_cast<int>(syscall(SYS_gettid));
  s.n = backtrace(s.pc, kDepth);
  // Frame 0..1 are this handler and the signal trampoline; put the interrupted pc first.
  auto *ctx = static_cast<ucontext_t *>(uc);
  void *rip = reinterpret_cast<void *>(ctx->uc_mcontext.gregs[REG_RIP]);
  int k = 0;
  while (k < s.n && s.pc[k] != rip) k++;
  if (k == s.n) { s.pc[0] = rip; s.n = 1; return; }
  if (k) { memmove(s.pc, s.pc + k, (s.n - k) * sizeof(void *)); s.n -= k; }
}

void dump() {
  const char *out = getenv("SPROF");
  if (!out || !g_samples) return;
  g_stop.store(true);
  FILE *f = fopen(out, "w");
  if (!f) return;
  size_t n = g_count.load() < kMax ? g_count.load() : kMax;
  fprintf(f, "SPROF period_us=%s samples=%zu dropped=%zu\n", getenv("SPROF_US") ? getenv("SPROF_US") : "200", n,
          g_dropped.load());
  for (size_t i = 0; i < n; i++) {
    fprintf(f, "S%d", g_samples[i].tid);
    for (int j = 0; j < g_samples[i].n; j++) fprintf(f, " %lx", reinterpret_cast<unsigned long>(g_samples[i].pc[j]));
    fputc('\n', f);
  }
  FILE *m = fopen("/proc/self/maps", "r");
  char line[4096];
  while (m && fgets(line, sizeof line, m)) fprintf(f, "M %s", line);
  if (m) fclose(m);
  fclose(f);
}

__attribute__((constructor)) void start() {
  if (!getenv("SPROF")) return;
  g_samples = static_cast<Sample *>(calloc(kMax, sizeof(Sample)));
  void *warm[4];
  backtrace(warm, 4);  // loads the unwinder outside the signal handler
  struct sigaction sa = {};
  sa.sa_sigaction = on_prof;
  sa.sa_flags = SA_SIGINFO | SA_RESTART;
  sigaction(SIGPROF, &sa, nullptr);
  g_us = getenv("SPROF_US") ? atol(getenv("SPROF_US")) : 200;
  arm_this_thread();
  atexit(dump);
}
}  // namespace

extern "C" __attribute__((visibility("default"))) int pthread_create(pthread_t *th, const pthread_attr_t *attr,
                                                                    void *(*fn)(void *), void *arg) {
  using Real = int (*)(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
  static Real real = reinterpret_cast<Real>(dlvsym(RTLD_NEXT, "pthread_create", "GLIBC_2.34"));
  if (!real) real = reinterpret_cast<Real>(dlsym(RTLD_NEXT, "pthread_create"));
  if (!g_samples) return real(th, attr, fn, arg);
  auto *st = static_cast<Start *>(malloc(sizeof(Start)));
  st->fn = fn;
  st->arg = arg;
  int rc = real(th, attr, thread_entry, st);
  if (rc) free(st);
  return rc;
}

// Mesa starts its worker threads (threaded context, shader compiles) with C11 thrd_create, which glibc
// implements without going through the pthread_create symbol, so wrap it too.
typedef int (*thrd_start_t)(void *);
typedef unsigned long thrd_t;
namespace {
struct ThrdStart { thrd_start_t fn; void *arg; };
void *thrd_entry(void *p) {
  ThrdStart st = *static_cast<ThrdStart *>(p);
  free(p);
  arm_this_thread();
  return reinterpret_cast<void *>(static_cast<intptr_t>(st.fn(st.arg)));
}
}  // namespace
extern "C" __attribute__((visibility("default"))) int thrd_create(thrd_t *th, thrd_start_t fn, void *arg) {
  using Real = int (*)(thrd_t *, thrd_start_t, void *);
  static Real real = reinterpret_cast<Real>(dlsym(RTLD_NEXT, "thrd_create"));
  if (!g_samples) return real(th, fn, arg);
  // thrd_create's result codes: 0 thrd_success, 1 thrd_nomem, 2 thrd_error on glibc
  auto *st = static_cast<ThrdStart *>(malloc(sizeof(ThrdStart)));
  st->fn = fn;
  st->arg = arg;
  using RealP = int (*)(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
  static RealP realp = reinterpret_cast<RealP>(dlvsym(RTLD_NEXT, "pthread_create", "GLIBC_2.34"));
  int rc = realp(reinterpret_cast<pthread_t *>(th), nullptr, thrd_entry, st);
  if (rc) { free(st); return rc == ENOMEM ? 1 : 2; }
  return 0;
}
