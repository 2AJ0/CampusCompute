/*
 * workers.c - Worker processes and failure detection (FR6).
 *
 * The parent forks N worker processes. Each worker "runs" one lab job.
 * Optionally ONE worker is told to fail in a controlled, SIMULATED way:
 *    -m exit   : worker calls exit(SIM_FAIL_CODE)  (abnormal exit status)
 *    -m signal : worker sends itself SIGKILL       (simulated crash)
 * These are deliberate test failures, NOT real operating-system faults.
 *
 * The parent collects every child with waitpid() and decodes the status
 * with WIFEXITED / WEXITSTATUS / WIFSIGNALED / WTERMSIG.
 */

#include "common.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define MAX_WORKERS    16
#define SIM_FAIL_CODE  42

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void worker_body(int wno, int fail, const char *mode)
{
    unsigned long chk = (unsigned long)wno;
    printf("  [worker %d pid %d ppid %d] started job J%d\n", wno, getpid(), getppid(), wno);
    fflush(stdout);
    for (int step = 0; step < 4; step++) {
        for (unsigned long i = 0; i < 200000UL; i++) chk = chk * 31 + i;
        usleep((useconds_t)(20000 * wno));
        if (fail && step == 1) {
            printf("  [worker %d pid %d] *** SIMULATED FAILURE injected (mode=%s) ***\n", wno, getpid(), mode);
            fflush(stdout);
            if (!strcmp(mode, "signal")) kill(getpid(), SIGKILL);
            _exit(SIM_FAIL_CODE);
        }
    }
    printf("  [worker %d pid %d] job J%d completed (checksum %lu)\n", wno, getpid(), wno, chk % 100000);
    fflush(stdout);
    _exit(0);
}

static void workers_usage(void)
{
    fprintf(stderr, "usage: %s workers [-n count 1..%d] [-F worker_to_fail] [-m exit|signal]\n", CC_PROG, MAX_WORKERS);
}

int cmd_workers(int argc, char **argv)
{
    long n = 4, fail_no = 0;
    const char *mode = "exit";
    pid_t pids[MAX_WORKERS];
    int created = 0, ok_count = 0, fail_count = 0, unexpected = 0;
    double t0 = now_ms();

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-n") && i + 1 < argc) {
            if (parse_int(argv[++i], 1, MAX_WORKERS, &n)) { fprintf(stderr, "error: worker count '%s' must be 1..%d\n", argv[i], MAX_WORKERS); return 2; }
        } else if (!strcmp(argv[i], "-F") && i + 1 < argc) {
            if (parse_int(argv[++i], 1, MAX_WORKERS, &fail_no)) { fprintf(stderr, "error: worker to fail '%s' must be 1..%d\n", argv[i], MAX_WORKERS); return 2; }
        } else if (!strcmp(argv[i], "-m") && i + 1 < argc) {
            mode = argv[++i];
            if (strcmp(mode, "exit") && strcmp(mode, "signal")) { fprintf(stderr, "error: failure mode '%s' must be 'exit' or 'signal'\n", mode); return 2; }
        } else {
            fprintf(stderr, "error: unexpected or incomplete option '%s'\n", argv[i]);
            workers_usage();
            return 2;
        }
    }
    if (fail_no > n) { fprintf(stderr, "error: -F %ld but only %ld workers\n", fail_no, n); return 2; }

    print_banner(fail_no ? "WORKER PROCESSES - WITH CONTROLLED SIMULATED FAILURE" : "WORKER PROCESSES - NORMAL COMPLETION");
    printf("Parent pid %d creating %ld worker(s) with fork()", getpid(), n);
    if (fail_no) printf("; worker %ld will fail on purpose (mode: %s)", fail_no, mode);
    printf("\n\n");
    fflush(stdout);
    cc_log("WORKERS", "start n=%ld fail=%ld mode=%s", n, fail_no, mode);

    for (int w = 1; w <= n; w++) {
        pid_t p = fork();
        if (p < 0) { perror("fork"); break; }
        if (p == 0) worker_body(w, w == fail_no, mode);
        pids[created++] = p;
        printf("  [parent] fork() -> worker %d has pid %d\n", w, p);
    }
    fflush(stdout);

    /* Collect children in the order they terminate. */
    printf("\n");
    int reaped = 0;
    while (reaped < created) {
        int st, wno = 0;
        pid_t p = waitpid(-1, &st, 0);
        if (p < 0) {
            if (errno == EINTR) continue;
            perror("waitpid");
            break;
        }
        reaped++;
        for (int i = 0; i < created; i++) if (pids[i] == p) wno = i + 1;

        if (WIFEXITED(st) && WEXITSTATUS(st) == 0) {
            printf("  [parent] waitpid: worker %d (pid %d) exited normally, status 0 -> SUCCESS\n", wno, p);
            ok_count++;
            cc_log("WORKERS", "worker %d pid %d exited 0", wno, p);
        } else if (WIFEXITED(st)) {
            printf("  [parent] waitpid: worker %d (pid %d) exited with status %d -> FAILURE DETECTED%s\n", wno, p,
                   WEXITSTATUS(st), (wno == fail_no && WEXITSTATUS(st) == SIM_FAIL_CODE) ? " (simulated, expected)" : "");
            if (wno == fail_no) fail_count++; else unexpected++;
            cc_log("WORKERS", "worker %d pid %d exit status %d (SIMULATED FAILURE)", wno, p, WEXITSTATUS(st));
        } else if (WIFSIGNALED(st)) {
            printf("  [parent] waitpid: worker %d (pid %d) killed by signal %d (%s) -> FAILURE DETECTED%s\n", wno, p,
                   WTERMSIG(st), strsignal(WTERMSIG(st)), wno == fail_no ? " (simulated, expected)" : "");
            if (wno == fail_no) fail_count++; else unexpected++;
            cc_log("WORKERS", "worker %d pid %d terminated by signal %d (SIMULATED FAILURE)", wno, p, WTERMSIG(st));
        }
    }

    printf("\nSummary (%.0f ms):\n", now_ms() - t0);
    printf("  workers created          = %d\n", created);
    printf("  workers reaped (waitpid) = %d\n", reaped);
    printf("  completed successfully   = %d\n", ok_count);
    printf("  simulated failures found = %d%s\n", fail_count, fail_no ? " (injected deliberately for testing)" : "");
    printf("  unexpected failures      = %d\n", unexpected);
    if (fail_no)
        printf("  NOTE: the failure above is a controlled SIMULATION, not a real OS failure.\n");
    int st;
    printf("  zombie check: waitpid(-1, WNOHANG) -> %s\n",
           (waitpid(-1, &st, WNOHANG) == -1 && errno == ECHILD) ? "no children left (ECHILD), no zombies" : "children remain!");
    int expected_ok = (int)n - (fail_no ? 1 : 0);
    int pass = created == n && reaped == created && ok_count == expected_ok && unexpected == 0 &&
               fail_count == (fail_no ? 1 : 0);
    printf("  RESULT: %s\n", pass ? "PASS - parent accurately detected every worker outcome" : "FAIL");
    return pass ? 0 : 1;
}
