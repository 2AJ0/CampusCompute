/*
 * common.h - Shared constants and helper prototypes for CampusCompute.
 *
 * Team:  Athul Jenson, Deepak
 * Course: Operating Systems (UE25CS242A) - Level 3 Mini-Project
 */
#ifndef CC_COMMON_H
#define CC_COMMON_H

#include <stdio.h>

#define CC_PROG        "campuscompute"
#define CC_VERSION     "1.0"
#define CC_LOG_DIR     "logs"
#define CC_LOG_FILE    "logs/campuscompute.log"   /* general event log      */
#define CC_ACT_LOG     "logs/activity.log"        /* producer-consumer log  */

/* Every POSIX IPC object created by this program starts with this prefix,
 * so cleanup only ever touches objects that belong to CampusCompute. */
#define CC_IPC_PREFIX  "cc_campus_"

/* Thread-safe and fork-safe append to logs/campuscompute.log */
void cc_log(const char *module, const char *fmt, ...);

/* Strict integer parser: returns 0 on success, -1 on malformed/out-of-range */
int  parse_int(const char *s, long min, long max, long *out);

/* Pretty section header */
void print_banner(const char *title);

/* Make sure logs/ exists */
int  ensure_log_dir(void);

/* Subcommands (each returns 0 on success, non-zero on error) */
int cmd_schedule(int argc, char **argv);
int cmd_logger(int argc, char **argv);
int cmd_ipc(int argc, char **argv);
int cmd_bankers(int argc, char **argv);
int cmd_workers(int argc, char **argv);
int cmd_rlimit(int argc, char **argv);
int cmd_status(int argc, char **argv);
int cmd_cleanup(int argc, char **argv);

#endif
