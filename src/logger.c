/*
 * logger.c - Concurrent activity logger (FR3).
 *
 * Bounded producer-consumer queue built with POSIX threads:
 *   - Producers = simulated lab terminals generating job events.
 *   - Consumers = logger threads that drain the queue into logs/activity.log.
 *   - A single mutex protects the circular buffer and counters.
 *   - Condition variable 'not_full'  : producers wait while the buffer is full.
 *   - Condition variable 'not_empty' : consumers wait while the buffer is empty.
 *   - Clean shutdown: after all producers are joined the main thread sets
 *     'producers_done' and broadcasts 'not_empty'; consumers drain whatever is
 *     left and exit when the buffer is empty AND producers are done.
 */

#include "common.h"

#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MAX_BUF        64
#define MAX_PRODUCERS  16
#define MAX_CONSUMERS  16

typedef struct {
    int  seq;           /* global sequence number         */
    int  producer;      /* which terminal produced it     */
    char text[96];      /* event description              */
} event_t;

typedef struct {
    event_t buf[MAX_BUF];
    int capacity, head, tail, count;
    int next_seq;
    int producers_done;
    /* statistics */
    int produced, consumed, max_occupancy, full_waits, empty_waits;
    pthread_mutex_t lock;
    pthread_cond_t  not_full, not_empty;
    FILE *out;
} bqueue_t;

typedef struct { bqueue_t *q; int id; int nevents; int consumed_by_me; } worker_arg_t;

static const char *EVENTS[] = { "SUBMITTED", "QUEUED", "DISPATCHED", "COMPLETED" };

static void ts_now(char *buf, size_t n)
{
    struct timespec ts; struct tm tm;
    clock_gettime(CLOCK_REALTIME, &ts);
    localtime_r(&ts.tv_sec, &tm);
    snprintf(buf, n, "%02d:%02d:%02d.%03ld", tm.tm_hour, tm.tm_min, tm.tm_sec, ts.tv_nsec / 1000000L);
}

static void *producer_main(void *p)
{
    worker_arg_t *a = p;
    bqueue_t *q = a->q;
    unsigned seed = (unsigned)(a->id * 7919);

    for (int i = 0; i < a->nevents; i++) {
        event_t e;
        int job = a->id * 100 + i / 4 + 1;
        e.producer = a->id;
        snprintf(e.text, sizeof e.text, "terminal-%d: job %d %s", a->id, job, EVENTS[i % 4]);
        usleep(200 + rand_r(&seed) % 800);           /* simulate work between events */

        pthread_mutex_lock(&q->lock);
        while (q->count == q->capacity) {            /* buffer FULL -> wait */
            q->full_waits++;
            pthread_cond_wait(&q->not_full, &q->lock);
        }
        e.seq = ++q->next_seq;
        q->buf[q->tail] = e;
        q->tail = (q->tail + 1) % q->capacity;
        q->count++;
        q->produced++;
        if (q->count > q->max_occupancy) q->max_occupancy = q->count;
        printf("  [producer %d] put  seq=%-3d occupancy %d/%d  %s\n", a->id, e.seq, q->count,
               q->capacity, e.text);
        pthread_cond_signal(&q->not_empty);
        pthread_mutex_unlock(&q->lock);
    }
    printf("  [producer %d] finished producing %d events\n", a->id, a->nevents);
    return NULL;
}

static void *consumer_main(void *p)
{
    worker_arg_t *a = p;
    bqueue_t *q = a->q;
    char ts[32];

    for (;;) {
        event_t e;
        pthread_mutex_lock(&q->lock);
        while (q->count == 0 && !q->producers_done) {  /* buffer EMPTY -> wait */
            q->empty_waits++;
            pthread_cond_wait(&q->not_empty, &q->lock);
        }
        if (q->count == 0 && q->producers_done) {      /* nothing left: exit cleanly */
            pthread_mutex_unlock(&q->lock);
            break;
        }
        e = q->buf[q->head];
        q->head = (q->head + 1) % q->capacity;
        q->count--;
        q->consumed++;
        a->consumed_by_me++;
        /* write to the log file while holding the lock so lines stay ordered */
        ts_now(ts, sizeof ts);
        fprintf(q->out, "%s [consumer %d] seq=%03d producer=%d %s\n", ts, a->id, e.seq, e.producer, e.text);
        printf("  [consumer %d] took seq=%-3d occupancy %d/%d -> logged\n", a->id, e.seq, q->count, q->capacity);
        pthread_cond_signal(&q->not_full);
        pthread_mutex_unlock(&q->lock);
        usleep(1500);                                  /* logging is slower than producing */
    }
    printf("  [consumer %d] exiting cleanly after logging %d events\n", a->id, a->consumed_by_me);
    return NULL;
}

static void logger_usage(void)
{
    fprintf(stderr, "usage: %s logger [-p producers 1..%d] [-c consumers 1..%d] [-n events_per_producer 1..1000] [-b buffer 1..%d]\n",
            CC_PROG, MAX_PRODUCERS, MAX_CONSUMERS, MAX_BUF);
}

int cmd_logger(int argc, char **argv)
{
    long np = 3, nc = 2, ne = 8, cap = 4;
    pthread_t pt[MAX_PRODUCERS], ct[MAX_CONSUMERS];
    worker_arg_t pa[MAX_PRODUCERS], ca[MAX_CONSUMERS];
    bqueue_t q;
    int rc = 0, joined = 0, pcreated = 0, ccreated = 0;

    for (int i = 1; i < argc; i++) {
        long *dst = NULL, lo = 1, hi = 1;
        if (!strcmp(argv[i], "-p")) { dst = &np; hi = MAX_PRODUCERS; }
        else if (!strcmp(argv[i], "-c")) { dst = &nc; hi = MAX_CONSUMERS; }
        else if (!strcmp(argv[i], "-n")) { dst = &ne; hi = 1000; }
        else if (!strcmp(argv[i], "-b")) { dst = &cap; hi = MAX_BUF; }
        if (!dst || i + 1 >= argc) {
            fprintf(stderr, "error: unexpected or incomplete option '%s'\n", argv[i]);
            logger_usage();
            return 2;
        }
        if (parse_int(argv[++i], lo, hi, dst)) {
            fprintf(stderr, "error: value '%s' for %s must be an integer %ld..%ld\n", argv[i], argv[i - 1], lo, hi);
            return 2;
        }
    }

    print_banner("CONCURRENT ACTIVITY LOGGER (bounded producer-consumer, pthreads)");
    printf("Producers=%ld  Consumers=%ld  Events/producer=%ld  Buffer capacity=%ld\n", np, nc, ne, cap);
    printf("Sync: 1 mutex + 2 condition variables (not_full, not_empty)\n\n");

    if (ensure_log_dir()) return 1;
    memset(&q, 0, sizeof q);
    q.capacity = (int)cap;
    q.out = fopen(CC_ACT_LOG, "a");
    if (!q.out) { perror("fopen " CC_ACT_LOG); return 1; }
    setvbuf(q.out, NULL, _IOLBF, 0);
    fprintf(q.out, "----- logger run: %ld producers, %ld consumers, %ld events each, buffer %ld -----\n", np, nc, ne, cap);
    pthread_mutex_init(&q.lock, NULL);
    pthread_cond_init(&q.not_full, NULL);
    pthread_cond_init(&q.not_empty, NULL);
    cc_log("LOGGER", "start producers=%ld consumers=%ld events=%ld buffer=%ld", np, nc, ne, cap);

    for (int i = 0; i < nc; i++) {
        ca[i] = (worker_arg_t){ &q, i + 1, 0, 0 };
        if ((errno = pthread_create(&ct[i], NULL, consumer_main, &ca[i])) != 0) { perror("pthread_create consumer"); rc = 1; break; }
        ccreated++;
    }
    for (int i = 0; rc == 0 && i < np; i++) {
        pa[i] = (worker_arg_t){ &q, i + 1, (int)ne, 0 };
        if ((errno = pthread_create(&pt[i], NULL, producer_main, &pa[i])) != 0) { perror("pthread_create producer"); rc = 1; break; }
        pcreated++;
    }

    /* 1) wait for all producers */
    for (int i = 0; i < pcreated; i++) { pthread_join(pt[i], NULL); joined++; }
    /* 2) tell consumers no more data is coming, wake every waiting consumer */
    pthread_mutex_lock(&q.lock);
    q.producers_done = 1;
    pthread_cond_broadcast(&q.not_empty);
    pthread_mutex_unlock(&q.lock);
    /* 3) wait for consumers to drain the queue and exit */
    for (int i = 0; i < ccreated; i++) { pthread_join(ct[i], NULL); joined++; }

    fprintf(q.out, "----- logger run complete: produced=%d consumed=%d -----\n", q.produced, q.consumed);
    fclose(q.out);
    pthread_cond_destroy(&q.not_full);
    pthread_cond_destroy(&q.not_empty);
    pthread_mutex_destroy(&q.lock);

    printf("\nThread shutdown report:\n");
    for (int i = 0; i < pcreated; i++) printf("  producer thread %d joined\n", i + 1);
    for (int i = 0; i < ccreated; i++) printf("  consumer thread %d joined (logged %d events)\n", i + 1, ca[i].consumed_by_me);
    printf("  threads created = %d, threads joined = %d\n", pcreated + ccreated, joined);
    printf("\nStatistics:\n");
    printf("  events produced          = %d (expected %ld)\n", q.produced, np * ne);
    printf("  events consumed/logged   = %d\n", q.consumed);
    printf("  items left in buffer     = %d\n", q.count);
    printf("  max buffer occupancy     = %d/%d\n", q.max_occupancy, q.capacity);
    printf("  producer waits (full)    = %d\n", q.full_waits);
    printf("  consumer waits (empty)   = %d\n", q.empty_waits);
    int ok = rc == 0 && q.produced == np * ne && q.consumed == q.produced && q.count == 0 &&
             joined == pcreated + ccreated;
    printf("  RESULT: %s\n", ok ? "PASS - every event logged exactly once, all threads terminated"
                                : "FAIL - mismatch detected");
    printf("  Log written to %s\n", CC_ACT_LOG);
    cc_log("LOGGER", "done produced=%d consumed=%d joined=%d result=%s", q.produced, q.consumed, joined, ok ? "PASS" : "FAIL");
    return ok ? 0 : 1;
}
