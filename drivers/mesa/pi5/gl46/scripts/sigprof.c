/* Minimal sampling profiler for hosts without perf or gdb (the M5 build
 * guest). LD_PRELOAD it; SIGPROF every SIGPROF_US microseconds of CPU time
 * records a backtrace and the resident size; at exit the samples and
 * /proc/self/maps go to $SIGPROF_OUT. sigprof-report.py turns them into
 * per-function counts and per-function memory growth.
 * With SIGPROF_FLUSH=1 a thread also appends new samples (and the maps) to
 * $SIGPROF_OUT every second, so a run the kernel kills for memory (SIGKILL,
 * rc 137) still leaves its samples.
 */
#define _GNU_SOURCE
#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <pthread.h>
#include <unistd.h>

#define DEPTH 48
#define MAXS 200000
static void *samples[MAXS][DEPTH];
static unsigned char depths[MAXS];
static unsigned rss_pages[MAXS];
static volatile unsigned count;
static unsigned written;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

/* Resident pages from /proc/self/statm with async-signal-safe calls only. */
static unsigned resident(void)
{
    char b[96];
    int fd = open("/proc/self/statm", O_RDONLY);
    if (fd < 0)
        return 0;
    ssize_t n = read(fd, b, sizeof b - 1);
    close(fd);
    if (n <= 0)
        return 0;
    b[n] = 0;
    const char *q = b;
    while (*q && *q != ' ')
        q++;
    unsigned v = 0;
    while (*q == ' ')
        q++;
    while (*q >= '0' && *q <= '9')
        v = v * 10 + (unsigned)(*q++ - '0');
    return v;
}

static void handler(int sig)
{
    (void)sig;
    unsigned i = count;
    if (i >= MAXS)
        return;
    depths[i] = (unsigned char)backtrace(samples[i], DEPTH);
    rss_pages[i] = resident();
    count = i + 1;
}

/* Appends maps and the samples not yet written. */
static void flush(const char *mode)
{
    const char *out = getenv("SIGPROF_OUT");
    if (!out)
        return;
    pthread_mutex_lock(&lock);
    FILE *f = fopen(out, mode);
    if (!f) {
        pthread_mutex_unlock(&lock);
        return;
    }
    FILE *m = fopen("/proc/self/maps", "r");
    char line[512];
    while (m && fgets(line, sizeof line, m))
        fprintf(f, "M %s", line);
    if (m)
        fclose(m);
    const unsigned end = count;
    const long kb = sysconf(_SC_PAGESIZE) / 1024;
    for (unsigned i = written; i < end; i++) {
        fprintf(f, "S R%lu", (unsigned long)rss_pages[i] * kb);
        for (unsigned j = 0; j < depths[i]; j++)
            fprintf(f, " %lx", (unsigned long)samples[i][j]);
        fprintf(f, "\n");
    }
    written = end;
    fclose(f);
    pthread_mutex_unlock(&lock);
}

static int flushing;

static void dump(void)
{
    struct itimerval off = {0};
    setitimer(ITIMER_PROF, &off, NULL);
    flush(flushing ? "a" : "w");
}

static void *flusher(void *arg)
{
    (void)arg;
    sigset_t all;
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, NULL);
    for (;;) {
        sleep(1);
        flush("a");
    }
    return NULL;
}

/* timeout(1) ends a long compile with SIGTERM: keep the samples. */
static void on_term(int sig)
{
    (void)sig;
    dump();
    _exit(124);
}

__attribute__((constructor)) static void start(void)
{
    void *warm[2];
    backtrace(warm, 2); /* load libgcc before the first signal */
    struct sigaction sa = {0};
    sa.sa_handler = handler;
    sa.sa_flags = SA_RESTART;
    sigaction(SIGPROF, &sa, NULL);
    long us = getenv("SIGPROF_US") ? atol(getenv("SIGPROF_US")) : 5000;
    struct itimerval it = {{0, us}, {0, us}};
    setitimer(ITIMER_PROF, &it, NULL);
    atexit(dump);
    signal(SIGTERM, on_term);
    if (getenv("SIGPROF_FLUSH") && getenv("SIGPROF_OUT")) {
        FILE *f = fopen(getenv("SIGPROF_OUT"), "w");
        if (f)
            fclose(f);
        flushing = 1;
        pthread_t t;
        pthread_create(&t, NULL, flusher, NULL);
    }
}
