/* SPDX-License-Identifier: MIT */
/* One session = one title in one guest. The record on disk says how the last one ended, also when the process
 * could say nothing any more: a record still "running" at the next start means that it was cut off. */
#ifndef TRINITY_SESSION_H
#define TRINITY_SESSION_H

#include <stdint.h>

#include "trinity/status.h"
#include "trinity/title.h"

typedef enum tp_end {
    TP_END_RUNNING = 0, /* not ended yet, or cut off */
    TP_END_FINISHED,    /* the title ended by itself */
    TP_END_USER,        /* back to the library */
    TP_END_NO_MEMORY,
    TP_END_GPU_LOST,
    TP_END_GUEST_ERROR
} tp_end;

typedef struct tp_session {
    uint64_t id;
    tp_guest_kind guest;
    tp_end end;
    char build[72];  /* what ran: the component's SHA-256 */
    char detail[160]; /* one line for the user and the log */
} tp_session;

const char *tp_end_name(tp_end end);

/* Written to a second file, flushed, then renamed: a power cut leaves the old or the new record, never half. */
tp_status tp_session_save(const char *path, const tp_session *session);
/* TP_ERR_NOT_FOUND: no record. TP_ERR_IO: a record that cannot be read as one. */
tp_status tp_session_load(const char *path, tp_session *out);

#endif
