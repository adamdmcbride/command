// LD_PRELOAD crash reporter: on SIGSEGV/SIGBUS/SIGABRT print each frame as "FRAME <object> <offset> <symbol>".
#define _GNU_SOURCE
#include <dlfcn.h>
#include <execinfo.h>
#include <signal.h>
#include <stdio.h>
#include <stdint.h>
#include <unistd.h>
static void report(int sig, siginfo_t *si, void *uc) {
    (void)uc; void *pc[64]; int n = backtrace(pc, 64);
    fprintf(stderr, "SIGNAL %d addr=%p frames=%d\n", sig, si->si_addr, n);
    for (int i = 0; i < n; i++) {
        Dl_info d = {0};
        if (dladdr(pc[i], &d) && d.dli_fname)
            fprintf(stderr, "FRAME %s 0x%lx %s\n", d.dli_fname, (unsigned long)((uintptr_t)pc[i] - (uintptr_t)d.dli_fbase), d.dli_sname ? d.dli_sname : "?");
        else fprintf(stderr, "FRAME ? %p ?\n", pc[i]);
    }
    fflush(stderr); signal(sig, SIG_DFL); raise(sig);
}
__attribute__((constructor)) static void install(void) {
    struct sigaction a = {0}; a.sa_sigaction = report; a.sa_flags = SA_SIGINFO;
    sigaction(SIGSEGV, &a, 0); sigaction(SIGBUS, &a, 0); sigaction(SIGABRT, &a, 0);
}
