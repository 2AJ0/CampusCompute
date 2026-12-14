# CampusCompute

**Intelligent Job Scheduling and Resource Management** — a modular C11 systems programming project implementing core Operating Systems concepts in Linux/POSIX.

Built for **Operating Systems (UE25CS242A) – Level 3 Mini-Project** by **Athul Jenson** and **Deepak**.

---

## Features

| Module | OS Concepts Demonstrated |
|---|---|
| **CPU Scheduling** (`src/scheduler.c`, `src/job.c`) | FCFS, Round Robin (configurable time quantum), Non-preemptive Priority Scheduling, side-by-side comparison, completion/turnaround/waiting time metrics |
| **Concurrent Activity Logger** (`src/logger.c`) | POSIX threads (`pthread`), bounded-buffer producer-consumer synchronization with mutexes and condition variables |
| **Inter-Process Communication** (`src/ipc.c`) | POSIX shared memory (`shm_open`, `mmap`) and named semaphores (`sem_open`) with clean resource teardown |
| **Deadlock Avoidance** (`src/bankers.c`) | Banker's Algorithm safety check and resource-request simulation for safe and unsafe states |
| **Worker Process Management** (`src/workers.c`) | Child process spawning with `fork()`, parent-side exit/signal failure detection via `waitpid()` |
| **Resource Limits & Cleanup** (`src/rlimit_demo.c`, `src/util.c`) | `setrlimit()` demonstrations (`CPU`, `NOFILE`, `AS`) and stale IPC object cleanup |

---

## Project Structure

```text
.
├── Makefile
├── include/          # Header files (common.h, job.h)
├── src/              # C11 source modules
├── data/             # Sample job lists & Banker's state files
├── tests/            # Automated test suite (run_tests.sh)
├── scripts/          # Helper scripts
└── logs/             # Runtime activity logs
```

---

## Build & Run

Requires `gcc`, `make`, and a POSIX/Linux environment (tested on Ubuntu / WSL).

```bash
# Build ./campuscompute
make

# Run an integrated demonstration of all modules
make run

# Run the automated test suite
make test

# Open the interactive menu
./campuscompute
```

### CLI Subcommands

```bash
./campuscompute help
./campuscompute schedule fcfs [-f data/jobs.txt]
./campuscompute schedule rr [-f data/jobs.txt] -q 2
./campuscompute schedule priority [-f data/jobs.txt]
./campuscompute schedule compare [-f data/jobs.txt] -q 2
./campuscompute logger [-p P] [-c C] [-n N] [-b B]
./campuscompute ipc [-w W] [-j J]
./campuscompute bankers safe | unsafe
./campuscompute bankers check data/bankers_safe.txt
./campuscompute bankers request <file> <pid> <r...>
./campuscompute workers [-n N] [-F K -m exit|signal]
./campuscompute rlimit [all|cpu|nofile|as]
./campuscompute status
./campuscompute cleanup [--logs]
```

### Cleanup

```bash
make clean      # Remove build artifacts and stale IPC objects
make distclean  # Also remove generated logs and submission archives
```
