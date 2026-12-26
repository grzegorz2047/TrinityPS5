/* SPDX-License-Identifier: MIT */
/* The session log. Two promises:
 *  - the first lines of a session are never lost, however much is written later;
 *  - a line that repeats cannot flood the disk: each message has a budget for each second, and what was
 *    left out is counted and said.
 * Both come from a real failure, in which one line repeated 41 million times and pushed out its own cause. */
#ifndef TRINITY_LOG_H
#define TRINITY_LOG_H

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>

#include "trinity/status.h"

typedef enum tp_level { TP_DEBUG, TP_INFO, TP_WARN, TP_ERROR } tp_level;

#define TP_LOG_KEYS 64

typedef struct tp_log_key {
    uint64_t hash;
    uint64_t window_start_ms;
    uint32_t written;
    uint64_t left_out;
    char tag[16];
} tp_log_key;

typedef struct tp_log {
    pthread_mutex_t lock;
    char path[512];
    FILE *head; /* <path>.log: the first head_bytes, then closed for good */
    FILE *tail; /* <path>.tail.log, moved to <path>.tail-1.log when full */
    uint64_t head_bytes, head_used;
    uint64_t tail_bytes, tail_used;
    uint32_t per_second;
    uint64_t (*now_ms)(void *ctx);
    void *now_ctx;
    tp_log_key keys[TP_LOG_KEYS];
} tp_log;

typedef struct tp_log_config {
    const char *path;     /* without ending */
    uint64_t head_bytes;  /* 0: 1 MiB */
    uint64_t tail_bytes;  /* 0: 4 MiB for each of the two tail files */
    uint32_t per_second;  /* lines of one message in a second; 0: 20 */
    uint64_t (*now_ms)(void *ctx); /* NULL: the monotonic clock */
    void *now_ctx;
} tp_log_config;

tp_status tp_log_open(tp_log *log, const tp_log_config *config);
/* One line. `fmt` identifies the message for the budget: two calls with one format share it. */
void tp_logf(tp_log *log, tp_level level, const char *tag, const char *fmt, ...)
#if defined(__MINGW32__)
    __attribute__((format(__MINGW_PRINTF_FORMAT, 4, 5)));
#else
    __attribute__((format(printf, 4, 5)));
#endif
/* Writes out what was counted but not said. */
void tp_log_close(tp_log *log);

uint64_t tp_monotonic_ms(void);

#endif
