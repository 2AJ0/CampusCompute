/*
 * scheduler.c - CPU scheduling algorithms (FR2).
 *
 *   FCFS      : jobs run in arrival order, non-preemptive.
 *   RR        : preemptive, fixed time quantum (default 2).
 *   PRIORITY  : non-preemptive, LOWER number = HIGHER priority.
 *
 * Tie-breaking rules (applied consistently):
 *   FCFS     : equal arrival time  -> smaller job ID first.
 *   PRIORITY : equal priority      -> earlier arrival first, then smaller job ID.
 *   RR       : jobs arriving at the same instant are queued by job ID; a job
 *              that arrives at the exact moment a quantum expires is placed
 *              in the ready queue BEFORE the preempted job.
 * When no job is ready the CPU is shown as IDLE until the next arrival.
 */
#include "common.h"
#include "job.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_SLICES 4096

typedef struct { int job_id; int start; int end; } slice_t;   /* job_id -1 = IDLE */

typedef struct {
    const char *name;
    slice_t slices[MAX_SLICES];
    int nslices;
    double avg_tat, avg_wt, avg_rt;
    int makespan, ctx_switches;
} sched_result_t;

/* ---------- helpers ---------- */

static void add_slice(sched_result_t *r, int id, int start, int end)
{
    if (end <= start) return;
    /* merge with previous slice if the same job continues */
    if (r->nslices > 0 && r->slices[r->nslices - 1].job_id == id &&
        r->slices[r->nslices - 1].end == start) {
        r->slices[r->nslices - 1].end = end;
        return;
    }
    if (r->nslices < MAX_SLICES)
        r->slices[r->nslices++] = (slice_t){ id, start, end };
}

/* order by arrival, then ID */
static int cmp_arrival(const void *a, const void *b)
{
    const job_t *x = a, *y = b;
    if (x->arrival != y->arrival) return x->arrival - y->arrival;
    return x->id - y->id;
}

static void finish_job(job_t *j, int t, const char *policy)
{
    j->completion = t;
    j->turnaround = j->completion - j->arrival;
    j->waiting    = j->turnaround - j->burst;
    j->response   = j->first_start - j->arrival;
    j->remaining  = 0;
    set_job_status(j, JOB_DONE, t, policy);
}

static void compute_averages(job_t *jobs, int n, sched_result_t *r)
{
    double tat = 0, wt = 0, rt = 0;
    int ctx = 0;
    for (int i = 0; i < n; i++) {
        tat += jobs[i].turnaround;
        wt  += jobs[i].waiting;
        rt  += jobs[i].response;
    }
    r->avg_tat = tat / n;
    r->avg_wt  = wt / n;
    r->avg_rt  = rt / n;
    r->makespan = r->nslices ? r->slices[r->nslices - 1].end : 0;
    for (int i = 1; i < r->nslices; i++)
        if (r->slices[i].job_id != -1) ctx++;
    r->ctx_switches = ctx;
}

/* ---------- FCFS ---------- */

static void run_fcfs(job_t *jobs, int n, sched_result_t *r)
{
    int t = 0;
    qsort(jobs, (size_t)n, sizeof *jobs, cmp_arrival);
    for (int i = 0; i < n; i++) {
        job_t *j = &jobs[i];
        if (t < j->arrival) {               /* CPU idle until job arrives */
            add_slice(r, -1, t, j->arrival);
            t = j->arrival;
        }
        set_job_status(j, JOB_READY, j->arrival, "FCFS");
        set_job_status(j, JOB_RUNNING, t, "FCFS");
        j->first_start = t;
        add_slice(r, j->id, t, t + j->burst);
        t += j->burst;
        finish_job(j, t, "FCFS");
    }
    compute_averages(jobs, n, r);
}

/* ---------- Non-preemptive Priority ---------- */

static void run_priority(job_t *jobs, int n, sched_result_t *r)
{
    int t = 0, done = 0;
    qsort(jobs, (size_t)n, sizeof *jobs, cmp_arrival);
    while (done < n) {
        int best = -1;
        for (int i = 0; i < n; i++) {
            job_t *j = &jobs[i];
            if (j->status == JOB_DONE || j->arrival > t) continue;
            if (j->status == JOB_NEW) set_job_status(j, JOB_READY, j->arrival, "PRIORITY");
            if (best < 0 ||
                j->priority < jobs[best].priority ||
                (j->priority == jobs[best].priority && j->arrival < jobs[best].arrival) ||
                (j->priority == jobs[best].priority && j->arrival == jobs[best].arrival &&
                 j->id < jobs[best].id))
                best = i;
        }
        if (best < 0) {                      /* nothing ready: idle to next arrival */
            int next = -1;
            for (int i = 0; i < n; i++)
                if (jobs[i].status != JOB_DONE && (next < 0 || jobs[i].arrival < next))
                    next = jobs[i].arrival;
            add_slice(r, -1, t, next);
            t = next;
            continue;
        }
        job_t *j = &jobs[best];
        set_job_status(j, JOB_RUNNING, t, "PRIORITY");
        j->first_start = t;
        add_slice(r, j->id, t, t + j->burst);
        t += j->burst;                       /* runs to completion (non-preemptive) */
        finish_job(j, t, "PRIORITY");
        done++;
    }
    compute_averages(jobs, n, r);
}

/* ---------- Round Robin ---------- */

static void run_rr(job_t *jobs, int n, int quantum, sched_result_t *r)
{
    int queue[MAX_JOBS * 2 + 1];          /* circular ready queue of job indexes */
    int head = 0, tail = 0, count = 0;
    int t = 0, done = 0, next_arrival = 0;
    const int QCAP = MAX_JOBS * 2 + 1;

#define ENQ(x) do { queue[tail] = (x); tail = (tail + 1) % QCAP; count++; } while (0)

    qsort(jobs, (size_t)n, sizeof *jobs, cmp_arrival);

    while (done < n) {
        /* admit every job that has arrived by time t (already sorted by arrival, ID) */
        while (next_arrival < n && jobs[next_arrival].arrival <= t) {
            set_job_status(&jobs[next_arrival], JOB_READY, jobs[next_arrival].arrival, "RR");
            ENQ(next_arrival);
            next_arrival++;
        }
        if (count == 0) {                    /* idle until next arrival */
            add_slice(r, -1, t, jobs[next_arrival].arrival);
            t = jobs[next_arrival].arrival;
            continue;
        }
        int idx = queue[head];
        head = (head + 1) % QCAP;
        count--;

        job_t *j = &jobs[idx];
        int run = j->remaining < quantum ? j->remaining : quantum;
        if (j->first_start < 0) j->first_start = t;
        set_job_status(j, JOB_RUNNING, t, "RR");
        add_slice(r, j->id, t, t + run);
        t += run;
        j->remaining -= run;

        /* new arrivals during this slice go in BEFORE the preempted job */
        while (next_arrival < n && jobs[next_arrival].arrival <= t) {
            set_job_status(&jobs[next_arrival], JOB_READY, jobs[next_arrival].arrival, "RR");
            ENQ(next_arrival);
            next_arrival++;
        }
        if (j->remaining > 0) {
            set_job_status(j, JOB_READY, t, "RR");
            ENQ(idx);
        } else {
            finish_job(j, t, "RR");
            done++;
        }
    }
#undef ENQ
    compute_averages(jobs, n, r);
}

/* ---------- output ---------- */

static void print_gantt(const sched_result_t *r)
{
    const int ROW = 8;                       /* wrap long charts so they fit a terminal */
    printf("\nGantt chart (timeline):\n");
    for (int s = 0; s < r->nslices; s += ROW) {
        int e = s + ROW < r->nslices ? s + ROW : r->nslices;
        printf("  ");
        for (int i = s; i < e; i++) printf("+--------");
        printf("+\n  ");
        for (int i = s; i < e; i++) {
            if (r->slices[i].job_id < 0) printf("|  IDLE  ");
            else printf("|  J%-4d ", r->slices[i].job_id);
        }
        printf("|\n  ");
        for (int i = s; i < e; i++) printf("+--------");
        printf("+\n  ");
        for (int i = s; i < e; i++) printf("%-9d", r->slices[i].start);
        printf("%d\n", r->slices[e - 1].end);
    }

    printf("\nExecution order: ");
    for (int i = 0; i < r->nslices; i++) {
        if (r->slices[i].job_id < 0) printf("IDLE[%d-%d]", r->slices[i].start, r->slices[i].end);
        else printf("J%d[%d-%d]", r->slices[i].job_id, r->slices[i].start, r->slices[i].end);
        if (i < r->nslices - 1) printf(" -> ");
    }
    printf("\n");
}

static int cmp_id(const void *a, const void *b) { return ((const job_t *)a)->id - ((const job_t *)b)->id; }

static void print_metrics(job_t *jobs, int n, const sched_result_t *r)
{
    qsort(jobs, (size_t)n, sizeof *jobs, cmp_id);
    printf("\nPer-job metrics (TAT = CT - AT, WT = TAT - BT, RT = first start - AT):\n");
    printf("  +-------+----+----+-----+----+-----+----+----+--------+\n");
    printf("  | Job   | AT | BT | Pri | CT | TAT | WT | RT | Status |\n");
    printf("  +-------+----+----+-----+----+-----+----+----+--------+\n");
    for (int i = 0; i < n; i++) {
        job_t *j = &jobs[i];
        printf("  | J%-4d | %2d | %2d | %3d | %2d | %3d | %2d | %2d | %-6s |\n", j->id, j->arrival,
               j->burst, j->priority, j->completion, j->turnaround, j->waiting, j->response,
               job_status_str(j->status));
    }
    printf("  +-------+----+----+-----+----+-----+----+----+--------+\n");
    printf("  Average Turnaround Time = %.2f\n", r->avg_tat);
    printf("  Average Waiting Time    = %.2f\n", r->avg_wt);
    printf("  Average Response Time   = %.2f\n", r->avg_rt);
    printf("  Makespan (all done at)  = %d, context switches = %d\n", r->makespan, r->ctx_switches);
}

static int all_done(const job_t *jobs, int n)
{
    for (int i = 0; i < n; i++)
        if (jobs[i].status != JOB_DONE) return 0;
    return 1;
}

/* Runs one policy on a private copy of the job set. */
static int run_policy(const char *policy, const job_t *orig, int n, int q, sched_result_t *r, int verbose)
{
    job_t jobs[MAX_JOBS];
    memcpy(jobs, orig, sizeof(job_t) * (size_t)n);
    reset_jobs(jobs, n);
    memset(r, 0, sizeof *r);

    if (strcmp(policy, "fcfs") == 0) {
        r->name = "FCFS";
        if (verbose) {
            print_banner("FCFS (First Come, First Served) - non-preemptive");
            printf("Tie-breaking rule: equal arrival time -> smaller job ID runs first.\n");
        }
        run_fcfs(jobs, n, r);
    } else if (strcmp(policy, "rr") == 0) {
        r->name = "Round Robin";
        if (verbose) {
            char t[80];
            snprintf(t, sizeof t, "ROUND ROBIN - preemptive, time quantum = %d", q);
            print_banner(t);
            printf("Time quantum: %d time unit(s).\n", q);
            printf("Tie-breaking rule: simultaneous arrivals queued by job ID; a job arriving\n"
                   "when a quantum expires is enqueued before the preempted job.\n");
        }
        run_rr(jobs, n, q, r);
    } else {
        r->name = "Priority (NP)";
        if (verbose) {
            print_banner("PRIORITY - non-preemptive (lower number = higher priority)");
            printf("Tie-breaking rule: equal priority -> earlier arrival, then smaller job ID.\n");
        }
        run_priority(jobs, n, r);
    }

    if (!all_done(jobs, n)) {
        fprintf(stderr, "internal error: not all jobs completed\n");
        return -1;
    }
    if (verbose) {
        print_gantt(r);
        print_metrics(jobs, n, r);
    }
    cc_log("SCHED", "%s finished: avgTAT=%.2f avgWT=%.2f avgRT=%.2f makespan=%d",
           r->name, r->avg_tat, r->avg_wt, r->avg_rt, r->makespan);
    return 0;
}

static void schedule_usage(void)
{
    fprintf(stderr,
            "usage: %s schedule <fcfs|rr|priority|compare|all> [-f jobfile] [-q quantum]\n"
            "  -f jobfile   job file (default data/jobs.txt), lines: <id> <arrival> <burst> <priority>\n"
            "  -q quantum   Round Robin time quantum 1..100 (default 2)\n", CC_PROG);
}

int cmd_schedule(int argc, char **argv)
{
    const char *file = "data/jobs.txt";
    const char *policy;
    long q = 2;
    job_t jobs[MAX_JOBS];
    int n;

    if (argc < 2) { schedule_usage(); return 2; }
    policy = argv[1];
    if (strcmp(policy, "fcfs") && strcmp(policy, "rr") && strcmp(policy, "priority") &&
        strcmp(policy, "compare") && strcmp(policy, "all")) {
        fprintf(stderr, "error: unknown scheduling policy '%s'\n", policy);
        schedule_usage();
        return 2;
    }
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "-f") == 0 && i + 1 < argc) {
            file = argv[++i];
        } else if (strcmp(argv[i], "-q") == 0 && i + 1 < argc) {
            if (parse_int(argv[++i], 1, 100, &q)) {
                fprintf(stderr, "error: time quantum '%s' must be an integer 1..100\n", argv[i]);
                return 2;
            }
        } else {
            fprintf(stderr, "error: unexpected or incomplete option '%s'\n", argv[i]);
            schedule_usage();
            return 2;
        }
    }

    n = load_jobs(file, jobs, MAX_JOBS);
    if (n < 0) return 1;
    printf("Job file: %s\n", file);
    print_jobs(jobs, n);

    sched_result_t *res = calloc(3, sizeof(sched_result_t));
    if (!res) { perror("calloc"); return 1; }
    int rc = 0;

    if (strcmp(policy, "compare") == 0 || strcmp(policy, "all") == 0) {
        int verbose = strcmp(policy, "all") == 0;
        const char *p[3] = { "fcfs", "rr", "priority" };
        for (int i = 0; i < 3 && rc == 0; i++) rc = run_policy(p[i], jobs, n, (int)q, &res[i], verbose);
        if (rc == 0) {
            print_banner("POLICY COMPARISON (same job set)");
            printf("  RR time quantum = %ld\n", q);
            printf("  +----------------+---------+---------+---------+----------+----------+\n");
            printf("  | Policy         | Avg TAT | Avg WT  | Avg RT  | Makespan | Switches |\n");
            printf("  +----------------+---------+---------+---------+----------+----------+\n");
            int best = 0;
            for (int i = 0; i < 3; i++) {
                printf("  | %-14s | %7.2f | %7.2f | %7.2f | %8d | %8d |\n", res[i].name, res[i].avg_tat,
                       res[i].avg_wt, res[i].avg_rt, res[i].makespan, res[i].ctx_switches);
                if (res[i].avg_wt < res[best].avg_wt) best = i;
            }
            printf("  +----------------+---------+---------+---------+----------+----------+\n");
            int best_rt = 0;
            for (int i = 1; i < 3; i++) if (res[i].avg_rt < res[best_rt].avg_rt) best_rt = i;
            printf("  Lowest average waiting time : %s (%.2f)\n", res[best].name, res[best].avg_wt);
            printf("  Lowest average response time: %s (%.2f)\n", res[best_rt].name, res[best_rt].avg_rt);
        }
    } else {
        rc = run_policy(policy, jobs, n, (int)q, &res[0], 1);
    }
    free(res);
    return rc ? 1 : 0;
}
