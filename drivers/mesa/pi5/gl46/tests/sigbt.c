// SIGABRT backtrace for latent-assert hunts: frame addresses as library+offset (for addr2line).
#define _GNU_SOURCE
#include <dlfcn.h>
#include <execinfo.h>
#include <signal.h>
#include <stdio.h>
#include <unistd.h>
static void h(int s) {
  void *f[64]; int n = backtrace(f, 64);
  for (int i = 0; i < n; i++) {
    Dl_info d;
    if (dladdr(f[i], &d) && d.dli_fname)
      fprintf(stderr, "BT %s 0x%lx %s\n", d.dli_fname, (unsigned long)((char *)f[i] - (char *)d.dli_fbase - 1), d.dli_sname ? d.dli_sname : "?");
  }
  signal(s, SIG_DFL); raise(s);
}
__attribute__((constructor)) static void init(void) { signal(SIGABRT, h); }
