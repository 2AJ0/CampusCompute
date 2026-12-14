/*
 * util.c - Logging, input parsing and small helpers.
 */

#include "common.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;

int ensure_log_dir(void)
{
    if (mkdir(CC_LOG_DIR, 0755) == -1 && errno != EEXIST) {
        perror("mkdir " CC_LOG_DIR);
        return -1;
    }
    return 0;
}

/*
 * Each log line is built in memory and written with ONE write() call on an
 * O_APPEND descriptor. O_APPEND makes the seek+write atomic, so lines from
 * different threads or forked processes never interleave mid-line.
 */
void cc_log(const char *module, const char *fmt, ...)
{
    char line[1024];
    struct timespec ts;
    struct tm tm;
    int len;
    va_list ap;

    clock_gettime(CLOCK_REALTIME, &ts);
    localtime_r(&ts.tv_sec, &tm);
    len = snprintf(line, sizeof line, "%04d-%02d-%02d %02d:%02d:%02d.%03ld [pid %d] [%-8s] ",
                   tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min,
                   tm.tm_sec, ts.tv_nsec / 1000000L, (int)getpid(), module);
    va_start(ap, fmt);
    len += vsnprintf(line + len, sizeof line - (size_t)len, fmt, ap);
    va_end(ap);
    if (len >= (int)sizeof line - 1) len = (int)sizeof line - 2;
    line[len++] = '\n';

    pthread_mutex_lock(&log_lock);
    if (ensure_log_dir() == 0) {
        int fd = open(CC_LOG_FILE, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0) {
            if (write(fd, line, (size_t)len) < 0) { /* best effort */ }
            close(fd);
        }
    }
    pthread_mutex_unlock(&log_lock);
}

int parse_int(const char *s, long min, long max, long *out)
{
    char *end;
    long v;
    if (s == NULL || *s == '\0') return -1;
    errno = 0;
    v = strtol(s, &end, 10);
    if (errno != 0 || *end != '\0' || v < min || v > max) return -1;
    *out = v;
    return 0;
}

void print_banner(const char *title)
{
    printf("\n==================================================================\n");
    printf("  %s\n", title);
    printf("==================================================================\n");
}
