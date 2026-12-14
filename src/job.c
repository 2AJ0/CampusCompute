/*
 * job.c - Job file loading, validation and lifecycle tracking (FR1).
 *
 * Job file format (one job per line, '#' starts a comment):
 *     <job_id> <arrival_time> <cpu_burst> <priority>
 */
#include "job.h"
#include "common.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *job_status_str(job_status_t s)
{
    switch (s) {
    case JOB_NEW:     return "NEW";
    case JOB_READY:   return "READY";
    case JOB_RUNNING: return "RUNNING";
    case JOB_DONE:    return "DONE";
    }
    return "?";
}

/* Records every lifecycle transition in the event log. */
void set_job_status(job_t *j, job_status_t s, int time, const char *policy)
{
    if (j->status != s)
        cc_log("JOB", "%s t=%d job J%d %s -> %s", policy, time, j->id,
               job_status_str(j->status), job_status_str(s));
    j->status = s;
}

void reset_jobs(job_t *jobs, int n)
{
    for (int i = 0; i < n; i++) {
        jobs[i].remaining   = jobs[i].burst;
        jobs[i].first_start = -1;
        jobs[i].completion  = jobs[i].turnaround = 0;
        jobs[i].waiting     = jobs[i].response   = 0;
        jobs[i].status      = JOB_NEW;
    }
}

int load_jobs(const char *path, job_t *jobs, int max)
{
    FILE *fp = fopen(path, "r");
    char line[256];
    int n = 0, lineno = 0, errors = 0;

    if (!fp) {
        fprintf(stderr, "error: cannot open job file '%s': ", path);
        perror(NULL);
        return -1;
    }

    while (fgets(line, sizeof line, fp)) {
        char *hash = strchr(line, '#');
        char tok[5][64];
        long v[4];
        int ntok, bad = 0;

        lineno++;
        if (hash) *hash = '\0';
        ntok = sscanf(line, "%63s %63s %63s %63s %63s", tok[0], tok[1], tok[2], tok[3], tok[4]);
        if (ntok <= 0) continue;                 /* blank or comment line */

        if (ntok != 4) {
            fprintf(stderr, "error: %s:%d: expected 4 fields <id> <arrival> <burst> <priority>, got %d\n",
                    path, lineno, ntok);
            errors++;
            continue;
        }
        if (parse_int(tok[0], 1, 9999, &v[0])) { fprintf(stderr, "error: %s:%d: job id '%s' must be an integer 1..9999\n", path, lineno, tok[0]); bad = 1; }
        if (parse_int(tok[1], 0, 100000, &v[1])) { fprintf(stderr, "error: %s:%d: arrival '%s' must be an integer >= 0\n", path, lineno, tok[1]); bad = 1; }
        if (parse_int(tok[2], 1, 10000, &v[2])) { fprintf(stderr, "error: %s:%d: burst '%s' must be an integer 1..10000\n", path, lineno, tok[2]); bad = 1; }
        if (parse_int(tok[3], 0, MAX_PRIORITY, &v[3])) { fprintf(stderr, "error: %s:%d: priority '%s' must be an integer 0..%d\n", path, lineno, tok[3], MAX_PRIORITY); bad = 1; }
        if (bad) { errors++; continue; }

        for (int i = 0; i < n; i++)
            if (jobs[i].id == (int)v[0]) {
                fprintf(stderr, "error: %s:%d: duplicate job id %ld\n", path, lineno, v[0]);
                bad = 1;
            }
        if (bad) { errors++; continue; }

        if (n >= max) {
            fprintf(stderr, "error: %s: too many jobs (max %d)\n", path, max);
            errors++;
            break;
        }
        jobs[n].id = (int)v[0];
        jobs[n].arrival = (int)v[1];
        jobs[n].burst = (int)v[2];
        jobs[n].priority = (int)v[3];
        n++;
    }
    fclose(fp);

    if (errors) {
        fprintf(stderr, "error: %d invalid line(s) in '%s'; refusing to schedule.\n", errors, path);
        return -1;
    }
    if (n == 0) {
        fprintf(stderr, "error: '%s' contains no jobs\n", path);
        return -1;
    }
    reset_jobs(jobs, n);
    cc_log("JOB", "loaded %d jobs from %s", n, path);
    return n;
}

void print_jobs(const job_t *jobs, int n)
{
    printf("Input job set (%d jobs):\n", n);
    printf("  +-------+---------+-------+----------+--------+\n");
    printf("  | Job   | Arrival | Burst | Priority | Status |\n");
    printf("  +-------+---------+-------+----------+--------+\n");
    for (int i = 0; i < n; i++)
        printf("  | J%-4d | %7d | %5d | %8d | %-6s |\n", jobs[i].id, jobs[i].arrival,
               jobs[i].burst, jobs[i].priority, job_status_str(jobs[i].status));
    printf("  +-------+---------+-------+----------+--------+\n");
}
