/*
 * ipc.c - Inter-process communication with POSIX shared memory and
 *         POSIX named semaphores (FR4).
 *
 * Design:
 *   The parent (dispatcher) creates a shared-memory "job table" and two
 *   named semaphores, then forks N cooperating worker processes.
 *   Each worker re-opens the shared memory and semaphores BY NAME
 *   (shm_open / sem_open), so they truly cooperate through named IPC objects.
 *
 *   sem "mutex" (init 1) : mutual exclusion on the shared table
 *   sem "done"  (init 0) : counting semaphore; a worker posts once per job
 *                          finished, the parent waits once per job.
 *
 *   Workers claim jobs from the table, compute a result and write it back.
 *   The parent reads the results from shared memory and verifies them.
 *   All IPC objects are unlinked at the end (also on Ctrl-C).
 *
 * Object names include the parent PID so concurrent runs never clash, and
 * all start with CC_IPC_PREFIX so cleanup never touches foreign objects.
 */

#include "common.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define IPC_MAX_JOBS     32
#define IPC_MAX_WORKERS  8

typedef struct {
    int  njobs;
    int  next_job;                    /* index of next unclaimed job */
    int  completed;
    int  burst[IPC_MAX_JOBS];         /* input written by parent     */
    long result[IPC_MAX_JOBS];        /* output written by workers   */
    int  worker_pid[IPC_MAX_JOBS];    /* which process ran the job   */
    int  worker_no[IPC_MAX_JOBS];
} shm_table_t;

static char shm_name[64], sem_mutex_name[64], sem_done_name[64];

/* Unlink only the objects this run created. Safe to call more than once. */
static void ipc_unlink_all(void)
{
    if (shm_name[0])       shm_unlink(shm_name);
    if (sem_mutex_name[0]) sem_unlink(sem_mutex_name);
    if (sem_done_name[0])  sem_unlink(sem_done_name);
}

static void on_sigint(int sig)
{
    (void)sig;
    ipc_unlink_all();
    static const char msg[] = "\n[ipc] interrupted - IPC objects unlinked\n";
    if (write(STDERR_FILENO, msg, sizeof msg - 1) < 0) { }
    _exit(130);
}

/* The "work" a job represents: deterministic so the parent can verify it. */
static long job_compute(int burst)
{
    long s = 0;
    for (int i = 1; i <= burst * 1000; i++) s += (long)i % 97;
    return s;
}

/* Lists /dev/shm entries that belong to CampusCompute (shm + sem.*). */
static int list_cc_ipc_objects(const char *label)
{
    DIR *d = opendir("/dev/shm");
    struct dirent *de;
    int n = 0;
    printf("  %s /dev/shm objects with prefix '%s':", label, CC_IPC_PREFIX);
    if (!d) { printf(" (cannot open /dev/shm)\n"); return -1; }
    while ((de = readdir(d)) != NULL)
        if (strstr(de->d_name, CC_IPC_PREFIX)) { printf("\n     /dev/shm/%s", de->d_name); n++; }
    closedir(d);
    printf(n ? "\n" : " none\n");
    return n;
}

/* Worker process body: opens IPC objects by name and processes jobs. */
static void worker_main(int wno)
{
    int fd = shm_open(shm_name, O_RDWR, 0);
    if (fd < 0) { perror("worker shm_open"); _exit(2); }
    shm_table_t *t = mmap(NULL, sizeof *t, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (t == MAP_FAILED) { perror("worker mmap"); _exit(2); }
    sem_t *mtx  = sem_open(sem_mutex_name, 0);
    sem_t *done = sem_open(sem_done_name, 0);
    if (mtx == SEM_FAILED || done == SEM_FAILED) { perror("worker sem_open"); _exit(2); }

    int handled = 0;
    for (;;) {
        sem_wait(mtx);                         /* --- critical section --- */
        int j = t->next_job < t->njobs ? t->next_job++ : -1;
        sem_post(mtx);                         /* --- end critical section --- */
        if (j < 0) break;

        printf("  [worker %d pid %d] claimed job %2d (burst %d)\n", wno, getpid(), j + 1, t->burst[j]);
        fflush(stdout);
        long r = job_compute(t->burst[j]);
        usleep((useconds_t)t->burst[j] * 15000);

        sem_wait(mtx);
        t->result[j] = r;
        t->worker_pid[j] = getpid();
        t->worker_no[j] = wno;
        t->completed++;
        sem_post(mtx);
        sem_post(done);                        /* signal parent: one more job finished */
        handled++;
    }
    cc_log("IPC", "worker %d handled %d jobs", wno, handled);
    munmap(t, sizeof *t);
    sem_close(mtx);
    sem_close(done);
    _exit(0);
}

static void ipc_usage(void)
{
    fprintf(stderr, "usage: %s ipc [-w workers 1..%d] [-j jobs 1..%d]\n", CC_PROG, IPC_MAX_WORKERS, IPC_MAX_JOBS);
}

int cmd_ipc(int argc, char **argv)
{
    long nworkers = 3, njobs = 8;
    pid_t pids[IPC_MAX_WORKERS];
    int created = 0, reaped = 0, rc = 0, fd = -1;
    shm_table_t *t = MAP_FAILED;
    sem_t *mtx = SEM_FAILED, *done = SEM_FAILED;
    struct sigaction sa, old_sa;

    for (int i = 1; i < argc; i++) {
        long *dst = NULL, hi = 0;
        if (!strcmp(argv[i], "-w")) { dst = &nworkers; hi = IPC_MAX_WORKERS; }
        else if (!strcmp(argv[i], "-j")) { dst = &njobs; hi = IPC_MAX_JOBS; }
        if (!dst || i + 1 >= argc) { fprintf(stderr, "error: unexpected or incomplete option '%s'\n", argv[i]); ipc_usage(); return 2; }
        if (parse_int(argv[++i], 1, hi, dst)) { fprintf(stderr, "error: value '%s' must be an integer 1..%ld\n", argv[i], hi); return 2; }
    }

    print_banner("IPC: POSIX SHARED MEMORY + NAMED SEMAPHORES");
    snprintf(shm_name, sizeof shm_name, "/%sshm_%d", CC_IPC_PREFIX, getpid());
    snprintf(sem_mutex_name, sizeof sem_mutex_name, "/%smutex_%d", CC_IPC_PREFIX, getpid());
    snprintf(sem_done_name, sizeof sem_done_name, "/%sdone_%d", CC_IPC_PREFIX, getpid());

    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sigint;
    sigaction(SIGINT, &sa, &old_sa);

    /* ---- create shared memory ---- */
    fd = shm_open(shm_name, O_CREAT | O_EXCL | O_RDWR, 0600);
    if (fd < 0) { perror("shm_open"); rc = 1; goto cleanup; }
    if (ftruncate(fd, sizeof(shm_table_t)) < 0) { perror("ftruncate"); rc = 1; goto cleanup; }
    t = mmap(NULL, sizeof *t, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (t == MAP_FAILED) { perror("mmap"); rc = 1; goto cleanup; }
    close(fd); fd = -1;

    /* ---- create named semaphores ---- */
    mtx = sem_open(sem_mutex_name, O_CREAT | O_EXCL, 0600, 1);
    if (mtx == SEM_FAILED) { perror("sem_open mutex"); rc = 1; goto cleanup; }
    done = sem_open(sem_done_name, O_CREAT | O_EXCL, 0600, 0);
    if (done == SEM_FAILED) { perror("sem_open done"); rc = 1; goto cleanup; }

    printf("Created shared memory  : %s (%zu bytes)\n", shm_name, sizeof(shm_table_t));
    printf("Created named semaphore: %s (mutex, initial value 1)\n", sem_mutex_name);
    printf("Created named semaphore: %s (done counter, initial value 0)\n", sem_done_name);
    list_cc_ipc_objects("Present");
    cc_log("IPC", "created %s %s %s", shm_name, sem_mutex_name, sem_done_name);

    /* ---- parent writes the job table into shared memory ---- */
    memset(t, 0, sizeof *t);
    t->njobs = (int)njobs;
    for (int i = 0; i < njobs; i++) t->burst[i] = 2 + (i * 3) % 7;
    printf("\nParent %d wrote %ld jobs into shared memory, forking %ld worker processes...\n\n",
           getpid(), njobs, nworkers);
    fflush(stdout);

    for (int w = 0; w < nworkers; w++) {
        pid_t p = fork();
        if (p < 0) { perror("fork"); rc = 1; break; }
        if (p == 0) {
            signal(SIGINT, SIG_DFL);
            worker_main(w + 1);                /* never returns */
        }
        pids[created++] = p;
    }

    /* ---- parent waits on the counting semaphore once per job ---- */
    if (rc == 0) {
        for (int i = 0; i < njobs; i++) {
            while (sem_wait(done) == -1 && errno == EINTR) { }
            printf("  [parent] sem_wait(done) returned -> %d/%ld jobs reported complete\n", i + 1, njobs);
        }
    }
    for (int i = 0; i < created; i++) {
        int st;
        if (waitpid(pids[i], &st, 0) == pids[i]) {
            reaped++;
            if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) { fprintf(stderr, "worker %d failed\n", pids[i]); rc = 1; }
        }
    }

    if (rc == 0) {
        int ok = 1;
        printf("\nResults read by parent from shared memory:\n");
        printf("  +-----+-------+--------+--------+-----------+--------+\n");
        printf("  | Job | Burst | Worker | PID    | Result    | Check  |\n");
        printf("  +-----+-------+--------+--------+-----------+--------+\n");
        for (int i = 0; i < njobs; i++) {
            int good = t->result[i] == job_compute(t->burst[i]);
            ok &= good;
            printf("  | %3d | %5d | %6d | %6d | %9ld | %-6s |\n", i + 1, t->burst[i], t->worker_no[i],
                   t->worker_pid[i], t->result[i], good ? "OK" : "BAD");
        }
        printf("  +-----+-------+--------+--------+-----------+--------+\n");
        printf("  jobs completed (shared counter) = %d/%ld, workers reaped = %d/%d\n", t->completed, njobs, reaped, created);
        if (!ok || t->completed != njobs) rc = 1;
        printf("  RESULT: %s\n", rc == 0 ? "PASS - all results exchanged correctly through shared memory" : "FAIL");
    }

cleanup:
    printf("\nCleaning up IPC resources created by this run...\n");
    if (fd >= 0) close(fd);
    if (t != MAP_FAILED) munmap(t, sizeof *t);
    if (mtx != SEM_FAILED) sem_close(mtx);
    if (done != SEM_FAILED) sem_close(done);
    ipc_unlink_all();
    printf("  munmap + shm_unlink(%s)\n  sem_close + sem_unlink(%s)\n  sem_close + sem_unlink(%s)\n",
           shm_name, sem_mutex_name, sem_done_name);
    int left = list_cc_ipc_objects("Remaining");
    printf("  IPC cleanup: %s\n", left == 0 ? "OK - no CampusCompute IPC objects remain" : "WARNING - objects remain");
    cc_log("IPC", "cleanup done, remaining objects=%d rc=%d", left, rc);
    shm_name[0] = sem_mutex_name[0] = sem_done_name[0] = '\0';
    sigaction(SIGINT, &old_sa, NULL);
    return rc;
}

/* ---------- status / cleanup subcommands (FR7, S20) ---------- */

int cmd_status(int argc, char **argv)
{
    (void)argc; (void)argv;
    print_banner("RESOURCE STATUS CHECK");
    int n = list_cc_ipc_objects("Current");
    printf("  Leftover CampusCompute IPC objects: %d\n", n < 0 ? 0 : n);

    /* any child processes of this program still alive? (we have none here) */
    int st;
    pid_t p = waitpid(-1, &st, WNOHANG);
    printf("  Un-reaped child processes of this process: %s\n",
           (p == -1 && errno == ECHILD) ? "none (ECHILD)" : "present");

    /* thread count of this process from /proc */
    FILE *f = fopen("/proc/self/status", "r");
    char line[256];
    while (f && fgets(line, sizeof line, f))
        if (!strncmp(line, "Threads:", 8)) printf("  Threads in this process: %ld (only the main thread)\n", strtol(line + 8, NULL, 10));
    if (f) fclose(f);

    struct stat sb;
    printf("  General log : %s (%s)\n", CC_LOG_FILE, stat(CC_LOG_FILE, &sb) == 0 ? "present" : "absent");
    printf("  Activity log: %s (%s)\n", CC_ACT_LOG, stat(CC_ACT_LOG, &sb) == 0 ? "present" : "absent");
    return 0;
}

int cmd_cleanup(int argc, char **argv)
{
    int logs = argc > 1 && !strcmp(argv[1], "--logs");
    if (argc > 1 && !logs) { fprintf(stderr, "usage: %s cleanup [--logs]\n", CC_PROG); return 2; }

    print_banner("CLEANUP (only CampusCompute-owned resources)");
    DIR *d = opendir("/dev/shm");
    struct dirent *de;
    int removed = 0;
    if (d) {
        while ((de = readdir(d)) != NULL) {
            char name[300];
            if (!strstr(de->d_name, CC_IPC_PREFIX)) continue;   /* never touch foreign objects */
            if (!strncmp(de->d_name, "sem.", 4)) {
                snprintf(name, sizeof name, "/%s", de->d_name + 4);
                if (sem_unlink(name) == 0) { printf("  removed semaphore %s\n", name); removed++; }
            } else {
                snprintf(name, sizeof name, "/%s", de->d_name);
                if (shm_unlink(name) == 0) { printf("  removed shared memory %s\n", name); removed++; }
            }
        }
        closedir(d);
    }
    printf("  stale IPC objects removed: %d\n", removed);
    if (logs) {
        int a = unlink(CC_LOG_FILE) == 0, b = unlink(CC_ACT_LOG) == 0;
        printf("  log files removed: %s %s\n", a ? CC_LOG_FILE : "", b ? CC_ACT_LOG : "");
    }
    return 0;
}
