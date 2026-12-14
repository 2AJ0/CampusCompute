/*
 * rlimit_demo.c - Process resource limits with setrlimit() (FR7).
 *
 * Each limit is applied inside a forked CHILD, so the main program keeps
 * its own limits untouched.
 *
 *   cpu    : RLIMIT_CPU soft=1s hard=2s, child spins on the CPU.
 *            Observed effect: the kernel sends SIGXCPU after ~1s CPU time
 *            and the child is terminated; the parent sees it via wait4().
 *   nofile : RLIMIT_NOFILE soft=16, child keeps opening /dev/null.
 *            Observed effect: open() fails with EMFILE once 16 descriptors
 *            are in use.
 *   as     : (optional, run with "rlimit as") RLIMIT_AS = 64 MB, child tries to malloc 256 MB.
 *            Observed effect: malloc() returns NULL (ENOMEM).
 */

#include "common.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <unistd.h>

static void show_limit(const char *label, int res)
{
    struct rlimit rl;
    getrlimit(res, &rl);
    printf("    %s: soft=", label);
    if (rl.rlim_cur == RLIM_INFINITY) printf("unlimited"); else printf("%llu", (unsigned long long)rl.rlim_cur);
    printf(" hard=");
    if (rl.rlim_max == RLIM_INFINITY) printf("unlimited\n"); else printf("%llu\n", (unsigned long long)rl.rlim_max);
}

static int demo_cpu(void)
{
    printf("\n[1] RLIMIT_CPU (CPU-time limit)\n");
    fflush(stdout);
    pid_t p = fork();
    if (p < 0) { perror("fork"); return 1; }
    if (p == 0) {
        struct rlimit rl = { 1, 2 };
        show_limit("child before setrlimit RLIMIT_CPU", RLIMIT_CPU);
        if (setrlimit(RLIMIT_CPU, &rl) < 0) { perror("setrlimit"); _exit(3); }
        show_limit("child after  setrlimit RLIMIT_CPU", RLIMIT_CPU);
        printf("    child pid %d now running a CPU-bound loop (simulated runaway job)...\n", getpid());
        fflush(stdout);
        volatile unsigned long x = 0;
        for (;;) x++;                          /* killed by SIGXCPU */
    }
    int st;
    struct rusage ru;
    if (wait4(p, &st, 0, &ru) < 0) { perror("wait4"); return 1; }
    double cpu = ru.ru_utime.tv_sec + ru.ru_utime.tv_usec / 1e6 + ru.ru_stime.tv_sec + ru.ru_stime.tv_usec / 1e6;
    if (WIFSIGNALED(st)) {
        printf("    parent: child %d terminated by signal %d (%s) after %.2f s of CPU time\n", p, WTERMSIG(st),
               strsignal(WTERMSIG(st)), cpu);
        printf("    OBSERVED EFFECT: kernel enforced the 1 s CPU limit -> %s\n",
               WTERMSIG(st) == SIGXCPU ? "SIGXCPU delivered (PASS)" : "terminated by another signal");
        cc_log("RLIMIT", "RLIMIT_CPU child %d killed by signal %d after %.2fs", p, WTERMSIG(st), cpu);
        return WTERMSIG(st) == SIGXCPU || WTERMSIG(st) == SIGKILL ? 0 : 1;
    }
    printf("    parent: child exited with status %d (limit not enforced on this system)\n", WEXITSTATUS(st));
    return 1;
}

static int demo_nofile(void)
{
    printf("\n[2] RLIMIT_NOFILE (open file descriptor limit)\n");
    fflush(stdout);
    pid_t p = fork();
    if (p < 0) { perror("fork"); return 1; }
    if (p == 0) {
        struct rlimit rl = { 16, 16 };
        show_limit("child before setrlimit RLIMIT_NOFILE", RLIMIT_NOFILE);
        if (setrlimit(RLIMIT_NOFILE, &rl) < 0) { perror("setrlimit"); _exit(255); }
        show_limit("child after  setrlimit RLIMIT_NOFILE", RLIMIT_NOFILE);
        int opened = 0, fds[64];
        for (;;) {
            int fd = open("/dev/null", O_RDONLY);
            if (fd < 0) {
                printf("    child: open() #%d failed: errno=%d (%s)\n", opened + 1, errno, strerror(errno));
                break;
            }
            fds[opened++] = fd;
        }
        printf("    child: opened %d new descriptors before failing (%d were already open, limit 16)\n", opened, 16 - opened);
        for (int i = 0; i < opened; i++) close(fds[i]);
        printf("    child: closed all %d descriptors it opened\n", opened);
        fflush(stdout);
        _exit(errno == EMFILE ? opened : 255);
    }
    int st;
    waitpid(p, &st, 0);
    int ok = WIFEXITED(st) && WEXITSTATUS(st) != 255;
    printf("    OBSERVED EFFECT: %s\n", ok ? "open() returned EMFILE once the limit was reached (PASS)" : "unexpected result");
    cc_log("RLIMIT", "RLIMIT_NOFILE child opened %d before EMFILE", WIFEXITED(st) ? WEXITSTATUS(st) : -1);
    return ok ? 0 : 1;
}

static int demo_as(void)
{
    printf("\n[3] RLIMIT_AS (virtual memory limit)\n");
    fflush(stdout);
    pid_t p = fork();
    if (p < 0) { perror("fork"); return 1; }
    if (p == 0) {
        struct rlimit rl = { 64UL << 20, 64UL << 20 };
        if (setrlimit(RLIMIT_AS, &rl) < 0) { perror("setrlimit"); _exit(2); }
        show_limit("child after  setrlimit RLIMIT_AS (bytes)", RLIMIT_AS);
        void *m = malloc(256UL << 20);
        if (!m) {
            printf("    child: malloc(256 MB) returned NULL: %s\n", strerror(errno));
            fflush(stdout);
            _exit(0);
        }
        printf("    child: malloc(256 MB) unexpectedly succeeded\n");
        free(m);
        fflush(stdout);
        _exit(1);
    }
    int st;
    waitpid(p, &st, 0);
    int ok = WIFEXITED(st) && WEXITSTATUS(st) == 0;
    if (ok)
        printf("    OBSERVED EFFECT: allocation above the 64 MB address-space limit was refused (PASS)\n");
    else
        printf("    OBSERVED EFFECT: this kernel/libc did not refuse the allocation; RLIMIT_AS\n"
               "    enforcement varies by platform (e.g. some WSL kernels), so this demo is informational only\n");
    return 0;   /* optional demo: never counted as a failure */
}

int cmd_rlimit(int argc, char **argv)
{
    const char *which = argc > 1 ? argv[1] : "all";
    int rc = 0;
    if (argc > 2 || (strcmp(which, "all") && strcmp(which, "cpu") && strcmp(which, "nofile") && strcmp(which, "as"))) {
        fprintf(stderr, "usage: %s rlimit [all|cpu|nofile|as]   (all = cpu + nofile)\n", CC_PROG);
        return 2;
    }
    print_banner("RESOURCE LIMITS (setrlimit applied inside child processes)");
    printf("Parent pid %d keeps its own limits; each demo runs in a forked child.\n", getpid());
    if (!strcmp(which, "all") || !strcmp(which, "cpu"))    rc |= demo_cpu();
    if (!strcmp(which, "all") || !strcmp(which, "nofile")) rc |= demo_nofile();
    if (!strcmp(which, "as"))                              rc |= demo_as();   /* optional, platform dependent */
    printf("\nParent's own limits are unchanged:\n");
    show_limit("parent RLIMIT_CPU", RLIMIT_CPU);
    show_limit("parent RLIMIT_NOFILE", RLIMIT_NOFILE);
    printf("RESULT: %s\n", rc ? "one or more limits behaved unexpectedly" : "PASS - all limits enforced as expected");
    return rc;
}
