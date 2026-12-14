#!/usr/bin/env bash
# CampusCompute automated test suite.
# Checks algorithm outputs against hand-calculated values and verifies
# error handling and cleanup. Run with:  make test   (or bash tests/run_tests.sh)
cd "$(dirname "$0")/.." || exit 1
BIN=./campuscompute
pass=0; fail=0

check() {   # check "<name>" "<command>" "<expected text>"
    local out
    out=$(eval "$2" 2>&1)
    if grep -qF -- "$3" <<<"$out"; then
        printf '  [PASS] %s\n' "$1"; pass=$((pass+1))
    else
        printf '  [FAIL] %s\n         expected to find: %s\n' "$1" "$3"; fail=$((fail+1))
    fi
}
check_exit() {   # check_exit "<name>" "<command>" <expected exit code>
    eval "$2" >/dev/null 2>&1; local rc=$?
    if [ "$rc" -eq "$3" ]; then printf '  [PASS] %s (exit %d)\n' "$1" "$rc"; pass=$((pass+1))
    else printf '  [FAIL] %s (exit %d, expected %d)\n' "$1" "$rc" "$3"; fail=$((fail+1)); fi
}

[ -x "$BIN" ] || { echo "build first: make"; exit 1; }
echo "CampusCompute test suite"
echo "-- FR1/FR2 scheduling (expected values calculated by hand for data/jobs.txt)"
check "FCFS avg waiting time 6.67"       "$BIN schedule fcfs"     "Average Waiting Time    = 6.67"
check "FCFS avg turnaround 11.17"        "$BIN schedule fcfs"     "Average Turnaround Time = 11.17"
check "FCFS idle gap 24-30"              "$BIN schedule fcfs"     "IDLE[24-30]"
check "RR q=2 order"                     "$BIN schedule rr -q 2"  "J1[0-2] -> J2[2-4] -> J3[4-6] -> J1[6-8] -> J4[8-10]"
check "RR q=2 avg waiting time 8.50"     "$BIN schedule rr -q 2"  "Average Waiting Time    = 8.50"
check "Priority order"                   "$BIN schedule priority" "J1[0-5] -> J2[5-8] -> J5[8-10] -> J4[10-16] -> J3[16-24]"
check "Priority avg waiting time 4.67"   "$BIN schedule priority" "Average Waiting Time    = 4.67"
check "Compare picks Priority (min WT)"  "$BIN schedule compare"  "Lowest average waiting time : Priority (NP) (4.67)"
echo "-- FR3 producer-consumer logger"
check "logger default run"               "$BIN logger"                         "RESULT: PASS"
check "logger stress 8P/4C/200 events"   "$BIN logger -p 8 -c 4 -n 200 -b 2"   "RESULT: PASS"
echo "-- FR4 IPC"
check "shared memory exchange"           "$BIN ipc -w 4 -j 16"    "RESULT: PASS"
check "IPC objects removed"              "$BIN ipc"               "IPC cleanup: OK"
echo "-- FR5 Banker's algorithm"
check "safe sequence"                    "$BIN bankers safe"      "Safe sequence: < P1, P3, P4, P0, P2 >"
check "unsafe state detected"            "$BIN bankers unsafe"    "RESULT: UNSAFE STATE"
check "request granted"                  "$BIN bankers request data/bankers_safe.txt 1 1 0 2" "GRANTED"
check "request denied (unsafe)"          "$BIN bankers request data/bankers_safe.txt 4 3 3 0" "DENIED and rolled back"
echo "-- FR6 workers"
check "normal completion"                "$BIN workers -n 4"               "completed successfully   = 4"
check "simulated exit failure"           "$BIN workers -n 4 -F 2"          "exited with status 42 -> FAILURE DETECTED"
check "simulated signal failure"         "$BIN workers -n 3 -F 3 -m signal" "killed by signal 9"
echo "-- FR7 limits and cleanup"
check "RLIMIT_CPU -> SIGXCPU"            "$BIN rlimit cpu"        "SIGXCPU delivered (PASS)"
check "RLIMIT_NOFILE -> EMFILE"          "$BIN rlimit nofile"     "EMFILE once the limit was reached (PASS)"
check "no leftover IPC objects"          "$BIN status"            "Leftover CampusCompute IPC objects: 0"
echo "-- FR8 error handling"
check_exit "unknown command"             "$BIN bogus"                                   2
check_exit "bad quantum"                 "$BIN schedule rr -q 0"                        2
check_exit "malformed job file"          "$BIN schedule fcfs -f data/jobs_invalid.txt"  1
check_exit "missing job file"            "$BIN schedule fcfs -f missing.txt"            1
check_exit "bad worker count"            "$BIN workers -n 0"                            2
check "invalid line reported"            "$BIN schedule fcfs -f data/jobs_invalid.txt"  "burst 'six' must be an integer"
echo
echo "Result: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
