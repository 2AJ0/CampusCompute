/*
 * job.h - Job representation and lifecycle (FR1).
 */
#ifndef CC_JOB_H
#define CC_JOB_H

#define MAX_JOBS      64
#define MAX_PRIORITY  99

typedef enum { JOB_NEW, JOB_READY, JOB_RUNNING, JOB_DONE } job_status_t;

typedef struct {
    int id;          /* unique positive job ID                         */
    int arrival;     /* arrival time (time units)                       */
    int burst;       /* CPU burst required                              */
    int priority;    /* 0 = highest priority, 99 = lowest               */
    /* runtime fields filled by the schedulers */
    int remaining;
    int first_start; /* -1 until the job is first dispatched            */
    int completion;
    int turnaround;  /* completion - arrival                            */
    int waiting;     /* turnaround - burst                              */
    int response;    /* first_start - arrival                           */
    job_status_t status;
} job_t;

/* Load and validate a job file. Returns number of jobs or -1 on error. */
int  load_jobs(const char *path, job_t *jobs, int max);
void reset_jobs(job_t *jobs, int n);
void print_jobs(const job_t *jobs, int n);
const char *job_status_str(job_status_t s);
void set_job_status(job_t *j, job_status_t s, int time, const char *policy);

#endif
