/* SPDX-License-Identifier: MIT */
#include "trinity/log.h"

#include <inttypes.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>

uint64_t tp_monotonic_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static uint64_t log_now(tp_log *log)
{
    return log->now_ms ? log->now_ms(log->now_ctx) : tp_monotonic_ms();
}

static uint64_t hash_text(uint64_t h, const char *s)
{
    for (; *s; s++)
        h = (h ^ (unsigned char)*s) * 0x100000001b3ull;
    return h;
}

tp_status tp_log_open(tp_log *log, const tp_log_config *config)
{
    if (!log || !config || !config->path || strlen(config->path) + 16 > sizeof(log->path))
        return TP_ERR_INVALID;
    memset(log, 0, sizeof(*log));
    strcpy(log->path, config->path);
    log->head_bytes = config->head_bytes ? config->head_bytes : 1u << 20;
    log->tail_bytes = config->tail_bytes ? config->tail_bytes : 4u << 20;
    log->per_second = config->per_second ? config->per_second : 20;
    log->now_ms = config->now_ms;
    log->now_ctx = config->now_ctx;

    char name[sizeof(log->path)];
    snprintf(name, sizeof(name), "%.*s.log", (int)(sizeof(name) - 16), log->path);
    log->head = fopen(name, "wb");
    if (!log->head)
        return TP_ERR_IO;
    if (pthread_mutex_init(&log->lock, NULL) != 0) {
        fclose(log->head);
        log->head = NULL;
        return TP_ERR_BACKEND;
    }
    return TP_OK;
}

static void put(tp_log *log, const char *line, size_t size)
{
    if (log->head) {
        if (log->head_used + size <= log->head_bytes) {
            fwrite(line, 1, size, log->head);
            fflush(log->head); /* a process that dies must leave its last line behind */
            log->head_used += size;
            return;
        }
        fclose(log->head);
        log->head = NULL;
    }
    char name[sizeof(log->path)], older[sizeof(log->path)];
    snprintf(name, sizeof(name), "%.*s.tail.log", (int)(sizeof(name) - 16), log->path);
    if (log->tail && log->tail_used + size > log->tail_bytes) {
        fclose(log->tail);
        log->tail = NULL;
        snprintf(older, sizeof(older), "%.*s.tail-1.log", (int)(sizeof(older) - 16), log->path);
        remove(older);
        rename(name, older);
    }
    if (!log->tail) {
        log->tail = fopen(name, "wb");
        log->tail_used = 0;
        if (!log->tail)
            return;
    }
    fwrite(line, 1, size, log->tail);
    fflush(log->tail);
    log->tail_used += size;
}

static void say_left_out(tp_log *log, tp_log_key *key, uint64_t now)
{
    if (!key->left_out)
        return;
    char line[160];
    int n = snprintf(line, sizeof(line), "%10" PRIu64 " W %-10s (%" PRIu64 " more lines like this left out)\n", now,
                     key->tag, key->left_out);
    key->left_out = 0;
    if (n > 0)
        put(log, line, (size_t)n < sizeof(line) ? (size_t)n : sizeof(line) - 1);
}

void tp_logf(tp_log *log, tp_level level, const char *tag, const char *fmt, ...)
{
    if (!log || !fmt)
        return;
    if (!tag)
        tag = "-";
    uint64_t now = log_now(log);
    uint64_t hash = hash_text(hash_text(0xcbf29ce484222325ull, tag), fmt);

    pthread_mutex_lock(&log->lock);
    tp_log_key *key = &log->keys[hash % TP_LOG_KEYS];
    if (key->hash != hash || now - key->window_start_ms >= 1000) {
        say_left_out(log, key, now);
        key->hash = hash;
        key->window_start_ms = now;
        key->written = 0;
        snprintf(key->tag, sizeof(key->tag), "%s", tag);
    }
    if (key->written >= log->per_second) {
        key->left_out++;
        pthread_mutex_unlock(&log->lock);
        return;
    }
    key->written++;

    char line[1024];
    static const char letters[] = "DIWE";
    int n = snprintf(line, sizeof(line), "%10" PRIu64 " %c %-10s ", now, letters[level & 3], tag);
    if (n > 0 && (size_t)n < sizeof(line) - 1) {
        va_list args;
        va_start(args, fmt);
        int m = vsnprintf(line + n, sizeof(line) - (size_t)n - 1, fmt, args);
        va_end(args);
        size_t used = strlen(line);
        if (m >= 0) {
            line[used++] = '\n';
            put(log, line, used);
        }
    }
    pthread_mutex_unlock(&log->lock);
}

void tp_log_close(tp_log *log)
{
    if (!log)
        return;
    pthread_mutex_lock(&log->lock);
    uint64_t now = log_now(log);
    for (size_t i = 0; i < TP_LOG_KEYS; i++)
        say_left_out(log, &log->keys[i], now);
    if (log->head)
        fclose(log->head);
    if (log->tail)
        fclose(log->tail);
    log->head = log->tail = NULL;
    pthread_mutex_unlock(&log->lock);
    pthread_mutex_destroy(&log->lock);
}
