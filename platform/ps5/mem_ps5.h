/* SPDX-License-Identifier: MIT */
#ifndef TRINITY_MEM_PS5_H
#define TRINITY_MEM_PS5_H

#include "trinity/mem.h"

typedef struct tp_ps5_memory {
    uint64_t free_bytes, walked_ms; /* the last walk over the pool; start with zeros */
    int walked;
} tp_ps5_memory;

/* The memory handed out holds old data: a client that needs zeros writes them BEFORE anyone else can see
 * the address. */
tp_mem_backend tp_ps5_mem_backend(tp_ps5_memory *state);

#endif
