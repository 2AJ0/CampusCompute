/*
 * bankers.c - Banker's algorithm for resource-safety analysis (FR5).
 *
 *   Need[i][j] = Max[i][j] - Allocation[i][j]
 *
 * Safety algorithm:
 *   Work = Available, Finish[i] = false
 *   repeat: find i with Finish[i] == false and Need[i] <= Work
 *           Work = Work + Allocation[i], Finish[i] = true, append Pi to sequence
 *   if every Finish[i] is true -> SAFE (sequence is a valid safe sequence)
 *   otherwise                  -> UNSAFE (remaining processes may deadlock)
 * Candidates are scanned in increasing process index (P0, P1, ...) on every
 * pass, so the reported safe sequence is deterministic.
 *
 * Also implements the resource-request algorithm (bankers request ...).
 *
 * Input file format ('#' comments allowed):
 *   n m                  (processes, resource types)
 *   Available            (m integers)
 *   Allocation           (n rows of m integers)
 *   Max                  (n rows of m integers)
 */
#include "common.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAXP 16
#define MAXR 8

typedef struct {
    int n, m;
    int avail[MAXR];
    int alloc[MAXP][MAXR];
    int max[MAXP][MAXR];
    int need[MAXP][MAXR];
} bank_t;

/* Reads the next integer token, skipping whitespace and '#' comments. */
static int next_int(FILE *fp, long *v, int *lineno)
{
    int c;
    char buf[32];
    int len = 0;
    for (;;) {
        c = fgetc(fp);
        if (c == EOF) return -1;
        if (c == '\n') (*lineno)++;
        if (c == '#') { while ((c = fgetc(fp)) != EOF && c != '\n') { } (*lineno)++; continue; }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        break;
    }
    while (c != EOF && c != ' ' && c != '\t' && c != '\n' && c != '\r' && c != '#' && len < 31) {
        buf[len++] = (char)c;
        c = fgetc(fp);
    }
    if (c != EOF) ungetc(c, fp);
    buf[len] = '\0';
    if (parse_int(buf, 0, 1000000, v)) {
        fprintf(stderr, "error: line %d: '%s' is not a non-negative integer\n", *lineno, buf);
        return -2;
    }
    return 0;
}

static int load_bank(const char *path, bank_t *b)
{
    FILE *fp = fopen(path, "r");
    long v;
    int ln = 1, r;
    if (!fp) { fprintf(stderr, "error: cannot open '%s': ", path); perror(NULL); return -1; }

#define READ(dst, what) do { r = next_int(fp, &v, &ln); \
        if (r) { if (r == -1) fprintf(stderr, "error: %s: unexpected end of file while reading %s\n", path, what); \
                 fclose(fp); return -1; } (dst) = (int)v; } while (0)

    READ(b->n, "process count");
    READ(b->m, "resource count");
    if (b->n < 1 || b->n > MAXP || b->m < 1 || b->m > MAXR) {
        fprintf(stderr, "error: %s: need 1..%d processes and 1..%d resource types\n", path, MAXP, MAXR);
        fclose(fp);
        return -1;
    }
    for (int j = 0; j < b->m; j++) READ(b->avail[j], "Available");
    for (int i = 0; i < b->n; i++) for (int j = 0; j < b->m; j++) READ(b->alloc[i][j], "Allocation");
    for (int i = 0; i < b->n; i++) for (int j = 0; j < b->m; j++) READ(b->max[i][j], "Max");
#undef READ
    if (next_int(fp, &v, &ln) != -1) {
        fprintf(stderr, "error: %s: extra data after Max matrix\n", path);
        fclose(fp);
        return -1;
    }
    fclose(fp);

    for (int i = 0; i < b->n; i++)
        for (int j = 0; j < b->m; j++) {
            if (b->alloc[i][j] > b->max[i][j]) {
                fprintf(stderr, "error: %s: Allocation[P%d][R%d]=%d exceeds Max=%d\n", path, i, j,
                        b->alloc[i][j], b->max[i][j]);
                return -1;
            }
            b->need[i][j] = b->max[i][j] - b->alloc[i][j];   /* Need = Max - Allocation */
        }
    return 0;
}

static void print_vec(const int *v, int m)
{
    for (int j = 0; j < m; j++) printf("%3d", v[j]);
}

static void print_state(const bank_t *b)
{
    printf("\nProcesses = %d, Resource types = %d\n", b->n, b->m);
    printf("Available :");
    print_vec(b->avail, b->m);
    printf("\n\n         ");
    const char *hdr[3] = { " Alloc", " Max", " Need" };
    for (int k = 0; k < 3; k++) printf("|%-*s", b->m * 3 + 1, hdr[k]);
    printf("|\n         ");
    for (int k = 0; k < 3; k++) {
        printf("|");
        for (int j = 0; j < b->m; j++) printf(" R%d", j);
        printf(" ");
    }
    printf("|\n");
    for (int i = 0; i < b->n; i++) {
        printf("   P%-4d ", i);
        printf("|"); print_vec(b->alloc[i], b->m); printf(" ");
        printf("|"); print_vec(b->max[i], b->m);   printf(" ");
        printf("|"); print_vec(b->need[i], b->m);  printf(" ");
        printf("|\n");
    }
    printf("(Need = Max - Allocation)\n");
}

/* Returns 1 if safe; fills seq[] with the safe sequence. Prints a trace. */
static int is_safe(const bank_t *b, int *seq, int *nseq, int trace)
{
    int work[MAXR], finish[MAXP] = { 0 };
    int count = 0, progress = 1, pass = 0;
    memcpy(work, b->avail, sizeof work);

    if (trace) { printf("\nSafety algorithm trace:\n  Work initially ="); print_vec(work, b->m); printf("\n"); }
    while (progress && count < b->n) {
        progress = 0;
        pass++;
        for (int i = 0; i < b->n; i++) {
            if (finish[i]) continue;
            int ok = 1;
            for (int j = 0; j < b->m; j++) if (b->need[i][j] > work[j]) { ok = 0; break; }
            if (trace) {
                printf("  pass %d: P%d Need", pass, i); print_vec(b->need[i], b->m);
                printf(" <= Work"); print_vec(work, b->m);
            }
            if (!ok) { if (trace) printf(" ? NO  -> P%d must wait\n", i); continue; }
            for (int j = 0; j < b->m; j++) work[j] += b->alloc[i][j];
            finish[i] = 1;
            seq[count++] = i;
            progress = 1;
            if (trace) { printf(" ? YES -> P%d finishes, Work = Work + Alloc =", i); print_vec(work, b->m); printf("\n"); }
        }
    }
    *nseq = count;
    if (trace && count < b->n) {
        printf("  No further process can proceed. Unfinished:");
        for (int i = 0; i < b->n; i++) if (!finish[i]) printf(" P%d", i);
        printf("\n");
    }
    return count == b->n;
}

static void report(const bank_t *b, int safe, const int *seq, int nseq)
{
    if (safe) {
        printf("\nRESULT: SAFE STATE. Safe sequence: < ");
        for (int k = 0; k < nseq; k++) printf("P%d%s", seq[k], k < nseq - 1 ? ", " : " ");
        printf(">\n");
    } else {
        printf("\nRESULT: UNSAFE STATE. Only %d of %d processes can be guaranteed to finish (", nseq, b->n);
        for (int k = 0; k < nseq; k++) printf("P%d%s", seq[k], k < nseq - 1 ? " " : "");
        printf("%s). No safe sequence exists; the system could deadlock.\n", nseq ? "" : "none");
    }
}

static void bankers_usage(void)
{
    fprintf(stderr,
            "usage: %s bankers safe                      (data/bankers_safe.txt)\n"
            "       %s bankers unsafe                    (data/bankers_unsafe.txt)\n"
            "       %s bankers check <file>\n"
            "       %s bankers request <file> <pid> <r0> <r1> ...  (resource-request algorithm)\n",
            CC_PROG, CC_PROG, CC_PROG, CC_PROG);
}

int cmd_bankers(int argc, char **argv)
{
    const char *file;
    bank_t b;
    int seq[MAXP], nseq, safe;

    if (argc < 2) { bankers_usage(); return 2; }
    if (!strcmp(argv[1], "safe") && argc == 2) file = "data/bankers_safe.txt";
    else if (!strcmp(argv[1], "unsafe") && argc == 2) file = "data/bankers_unsafe.txt";
    else if (!strcmp(argv[1], "check") && argc == 3) file = argv[2];
    else if (!strcmp(argv[1], "request") && argc >= 4) file = argv[2];
    else { fprintf(stderr, "error: invalid bankers arguments\n"); bankers_usage(); return 2; }

    memset(&b, 0, sizeof b);
    if (load_bank(file, &b)) return 1;

    if (!strcmp(argv[1], "request")) {
        long pid, req[MAXR];
        if (parse_int(argv[3], 0, b.n - 1, &pid)) { fprintf(stderr, "error: pid '%s' must be 0..%d\n", argv[3], b.n - 1); return 2; }
        if (argc != 4 + b.m) { fprintf(stderr, "error: expected %d request values, got %d\n", b.m, argc - 4); return 2; }
        for (int j = 0; j < b.m; j++)
            if (parse_int(argv[4 + j], 0, 1000000, &req[j])) { fprintf(stderr, "error: request value '%s' invalid\n", argv[4 + j]); return 2; }

        print_banner("BANKER'S ALGORITHM - RESOURCE REQUEST");
        printf("File: %s\n", file);
        print_state(&b);
        printf("\nRequest from P%ld:", pid);
        for (int j = 0; j < b.m; j++) printf(" %ld", req[j]);
        printf("\n");
        for (int j = 0; j < b.m; j++) if (req[j] > b.need[pid][j]) {
            printf("RESULT: DENIED - request exceeds P%ld's declared maximum need (error)\n", pid);
            return 0;
        }
        for (int j = 0; j < b.m; j++) if (req[j] > b.avail[j]) {
            printf("RESULT: P%ld MUST WAIT - resources not currently available\n", pid);
            return 0;
        }
        for (int j = 0; j < b.m; j++) {           /* pretend to allocate */
            b.avail[j] -= (int)req[j]; b.alloc[pid][j] += (int)req[j]; b.need[pid][j] -= (int)req[j];
        }
        printf("Pretending to allocate and re-checking safety...\n");
        safe = is_safe(&b, seq, &nseq, 1);
        report(&b, safe, seq, nseq);
        printf("DECISION: request %s\n", safe ? "GRANTED (new state is safe)" : "DENIED and rolled back (new state would be unsafe)");
        cc_log("BANKER", "request P%ld on %s -> %s", pid, file, safe ? "GRANTED" : "DENIED");
        return 0;
    }

    print_banner(!strcmp(argv[1], "unsafe") ? "BANKER'S ALGORITHM - UNSAFE STATE DEMO" : "BANKER'S ALGORITHM - SAFETY CHECK");
    printf("File: %s\n", file);
    print_state(&b);
    safe = is_safe(&b, seq, &nseq, 1);
    report(&b, safe, seq, nseq);
    cc_log("BANKER", "%s -> %s", file, safe ? "SAFE" : "UNSAFE");
    return 0;
}
