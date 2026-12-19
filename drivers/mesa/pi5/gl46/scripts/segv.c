#define _GNU_SOURCE
#include <execinfo.h>
#include <signal.h>
#include <unistd.h>
#include <link.h>
#include <stdio.h>
#include <dlfcn.h>
static void h(int s)
{
   void *f[64]; int n = backtrace(f, 64);
   for (int i = 0; i < n; i++) {
      Dl_info di; char b[512];
      if (dladdr(f[i], &di) && di.dli_fname) {
         int l = snprintf(b, sizeof b, "BT %s +0x%lx\n", di.dli_fname, (unsigned long)((char *)f[i] - (char *)di.dli_fbase));
         write(2, b, l);
      }
   }
   _exit(139);
}
__attribute__((constructor)) static void init(void) { signal(SIGSEGV, h); signal(SIGABRT, h); }
