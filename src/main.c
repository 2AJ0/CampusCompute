/*
 * main.c - CampusCompute: Intelligent Job Scheduling and Resource Management
 *
 * Command-line front end (FR8). Each feature is an independent subcommand,
 * and running with no arguments opens an interactive menu.
 *
 * Team:  Athul Jenson, Deepak
 * Course: Operating Systems (UE25CS242A) - Level 3 Mini-Project
 */

#include "common.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef int (*cmd_fn)(int, char **);

static void usage(FILE *out)
{
    fprintf(out,
        "CampusCompute v%s - Intelligent Job Scheduling and Resource Management\n"
        "Team:  Athul Jenson, Deepak\n\n"
        "usage: %s <command> [options]      (no command = interactive menu)\n\n"
        "Commands:\n"
        "  help                                   show this help\n"
        "  menu                                   interactive menu\n"
        "  schedule fcfs     [-f file]            FCFS scheduling                    (FR1, FR2)\n"
        "  schedule rr       [-f file] [-q N]     Round Robin, quantum N (default 2)  (FR2)\n"
        "  schedule priority [-f file]            non-preemptive Priority             (FR2)\n"
        "  schedule compare  [-f file] [-q N]     compare all three on same job set   (FR2)\n"
        "  schedule all      [-f file] [-q N]     full output of all three + compare  (FR2)\n"
        "  logger [-p P] [-c C] [-n N] [-b B]     pthread producer-consumer logger    (FR3)\n"
        "  ipc [-w W] [-j J]                      shared memory + named semaphores    (FR4)\n"
        "  bankers safe | unsafe                  Banker's safety algorithm demos     (FR5)\n"
        "  bankers check <file>                   safety check on your own state file (FR5)\n"
        "  bankers request <file> <pid> <r...>    resource-request algorithm          (FR5)\n"
        "  workers [-n N]                         fork/waitpid normal completion      (FR6)\n"
        "  workers [-n N] -F K [-m exit|signal]   worker K fails (SIMULATED)          (FR6)\n"
        "  rlimit [all|cpu|nofile|as]             setrlimit demonstrations            (FR7)\n"
        "  status                                 check leftover IPC objects/children (FR7)\n"
        "  cleanup [--logs]                       remove stale CampusCompute IPC objs (FR7)\n"
        "  run-all                                integrated run of every module + summary\n\n"
        "Job file format: <id> <arrival> <burst> <priority> per line, '#' = comment.\n"
        "Priority: 0 = highest. Logs: %s and %s\n",
        CC_VERSION, CC_PROG, CC_LOG_FILE, CC_ACT_LOG);
}

/* Integrated execution: runs every module and prints a summary table. */
static int cmd_run_all(void)
{
    struct { const char *name; cmd_fn fn; int argc; char *argv[8]; int rc; } steps[] = {
        { "FR2 Scheduling (FCFS/RR/Priority)", cmd_schedule, 4, { "schedule", "all", "-q", "2" }, 0 },
        { "FR3 Producer-consumer logger",      cmd_logger,   1, { "logger" }, 0 },
        { "FR4 Shared memory + semaphores",    cmd_ipc,      1, { "ipc" }, 0 },
        { "FR5 Banker's safe state",           cmd_bankers,  2, { "bankers", "safe" }, 0 },
        { "FR5 Banker's unsafe state",         cmd_bankers,  2, { "bankers", "unsafe" }, 0 },
        { "FR6 Workers normal completion",     cmd_workers,  1, { "workers" }, 0 },
        { "FR6 Simulated worker failure",      cmd_workers,  3, { "workers", "-F", "2" }, 0 },
        { "FR7 Resource limits",               cmd_rlimit,   1, { "rlimit" }, 0 },
        { "FR7 Resource status check",         cmd_status,   1, { "status" }, 0 },
    };
    int n = (int)(sizeof steps / sizeof steps[0]), failed = 0;
    time_t t0 = time(NULL);

    print_banner("CAMPUSCOMPUTE INTEGRATED RUN");
    cc_log("MAIN", "integrated run started");
    for (int i = 0; i < n; i++) {
        fflush(stdout);
        steps[i].rc = steps[i].fn(steps[i].argc, steps[i].argv);
        fflush(stdout);
        if (steps[i].rc) failed++;
    }
    print_banner("INTEGRATED RUN SUMMARY");
    printf("  +----+------------------------------------+--------+\n");
    printf("  | #  | Module                             | Result |\n");
    printf("  +----+------------------------------------+--------+\n");
    for (int i = 0; i < n; i++)
        printf("  | %2d | %-34s | %-6s |\n", i + 1, steps[i].name, steps[i].rc ? "FAIL" : "OK");
    printf("  +----+------------------------------------+--------+\n");
    printf("  %d/%d modules OK, elapsed %ld s. Logs: %s, %s\n", n - failed, n, (long)(time(NULL) - t0),
           CC_LOG_FILE, CC_ACT_LOG);
    cc_log("MAIN", "integrated run finished: %d/%d OK", n - failed, n);
    return failed ? 1 : 0;
}

static int read_line(const char *prompt, char *buf, size_t n)
{
    printf("%s", prompt);
    fflush(stdout);
    if (!fgets(buf, (int)n, stdin)) return -1;
    buf[strcspn(buf, "\r\n")] = '\0';
    return 0;
}

static int menu(void)
{
    char line[64];
    for (;;) {
        printf("\n========== CampusCompute Menu ==========\n"
               "  1) FCFS scheduling          7) Banker's safe state\n"
               "  2) Round Robin scheduling    8) Banker's unsafe state\n"
               "  3) Priority scheduling       9) Workers: normal completion\n"
               "  4) Compare policies         10) Workers: simulated failure\n"
               "  5) Producer-consumer logger 11) Resource limits\n"
               "  6) Shared memory IPC        12) Integrated run (all)\n"
               "  13) Status check            0) Exit\n");
        if (read_line("Choice: ", line, sizeof line) < 0) { printf("\n"); return 0; }
        long c;
        if (parse_int(line, 0, 13, &c)) {
            printf("error: '%s' is not a valid choice; enter a number 0..13\n", line);
            continue;
        }
        char q[16] = "2";
        char *a1[] = { "schedule", "fcfs" };
        char *a3[] = { "schedule", "priority" };
        char *a4[] = { "schedule", "compare" };
        char *a5[] = { "logger" };
        char *a6[] = { "ipc" };
        char *a7[] = { "bankers", "safe" };
        char *a8[] = { "bankers", "unsafe" };
        char *a9[] = { "workers" };
        char *a10[] = { "workers", "-F", "2" };
        char *a11[] = { "rlimit" };
        char *a13[] = { "status" };
        switch (c) {
        case 0: printf("Goodbye.\n"); return 0;
        case 1: cmd_schedule(2, a1); break;
        case 2: {
            long qv;
            if (read_line("Time quantum (1..100) [2]: ", q, sizeof q) < 0) return 0;
            if (q[0] == '\0') strcpy(q, "2");
            if (parse_int(q, 1, 100, &qv)) { printf("error: quantum must be an integer 1..100\n"); break; }
            char *a2[] = { "schedule", "rr", "-q", q };
            cmd_schedule(4, a2);
            break;
        }
        case 3: cmd_schedule(2, a3); break;
        case 4: cmd_schedule(2, a4); break;
        case 5: cmd_logger(1, a5); break;
        case 6: cmd_ipc(1, a6); break;
        case 7: cmd_bankers(2, a7); break;
        case 8: cmd_bankers(2, a8); break;
        case 9: cmd_workers(1, a9); break;
        case 10: cmd_workers(3, a10); break;
        case 11: cmd_rlimit(1, a11); break;
        case 12: cmd_run_all(); break;
        case 13: cmd_status(1, a13); break;
        }
    }
}

int main(int argc, char **argv)
{
    static const struct { const char *name; cmd_fn fn; } table[] = {
        { "schedule", cmd_schedule }, { "logger", cmd_logger }, { "ipc", cmd_ipc },
        { "bankers", cmd_bankers },   { "workers", cmd_workers }, { "rlimit", cmd_rlimit },
        { "status", cmd_status },     { "cleanup", cmd_cleanup },
    };

    setvbuf(stdout, NULL, _IOLBF, 0);   /* line-buffered so fork()ed output stays ordered */

    if (argc < 2) return menu();
    if (!strcmp(argv[1], "help") || !strcmp(argv[1], "-h") || !strcmp(argv[1], "--help")) { usage(stdout); return 0; }
    if (!strcmp(argv[1], "menu")) return menu();
    if (!strcmp(argv[1], "run-all")) {
        if (argc != 2) { fprintf(stderr, "error: run-all takes no arguments\n"); return 2; }
        return cmd_run_all();
    }
    for (size_t i = 0; i < sizeof table / sizeof table[0]; i++)
        if (!strcmp(argv[1], table[i].name)) {
            cc_log("MAIN", "command: %s", argv[1]);
            return table[i].fn(argc - 1, argv + 1);
        }

    fprintf(stderr, "error: unknown command '%s'\n\n", argv[1]);
    usage(stderr);
    return 2;
}
