/* SPDX-License-Identifier: MIT */
/* The one owner of direct memory in a session.
 *
 * Every part that needs direct memory (guest RAM, driver, textures, shaders, runtime) is a client of one
 * broker. The broker counts bytes AND page tables, because the console can run out of either one first.
 *
 *  - A client may have a floor: memory that others cannot take while it is unused.
 *  - Short of memory, the broker first asks clients to give back what they can do without.
 *  - A refusal is an answer (TP_ERR_NO_MEMORY), never an abort. When a client says it cannot go on without
 *    the memory, the session ends once, with a report made from a reserve taken at the start.
 *  - Warnings follow the measured growth of the session (time until empty), not fixed sizes. */
#ifndef TRINITY_MEM_H
#define TRINITY_MEM_H

#include <pthread.h>
#include <stdint.h>

#include "trinity/status.h"

#define TP_MEM_CLIENTS 16
#define TP_MEM_SMALL_PAGE (16u * 1024u)
#define TP_MEM_LARGE_PAGE (2u * 1024u * 1024u)

/* The console has one pool of page tables for the processor and one for the GPU. */
typedef struct tp_tables {
    uint64_t cpu, gpu;
} tp_tables;

typedef struct tp_mem_totals {
    uint64_t bytes_total, bytes_free;
    tp_tables tables_total, tables_free; /* as the platform measures them; total 0: not counted there */
} tp_mem_totals;

/* Once the broker is open, all three are called under its lock: a backend needs no lock of its own and must not
 * call the broker. */
typedef struct tp_mem_backend {
    void *ctx;
    tp_status (*query)(void *ctx, tp_mem_totals *out);
    tp_status (*map)(void *ctx, uint64_t bytes, uint64_t align, int large_pages, void **address, uint64_t *token);
    tp_status (*unmap)(void *ctx, void *address, uint64_t bytes, uint64_t token);
} tp_mem_backend;

typedef int tp_client;
typedef uint32_t tp_block; /* 0 is never a live block */

typedef enum tp_pressure { TP_MEM_EASY, TP_MEM_TIGHT, TP_MEM_CRITICAL, TP_MEM_ENDED } tp_pressure;

enum {
    TP_MEM_LARGE_PAGES = 1, /* whole 2 MiB pages: no page tables of the GPU */
    TP_MEM_REQUIRED = 2     /* the client cannot go on without it: a refusal ends the session */
};

typedef struct tp_client_info {
    const char *name;
    uint64_t floor;   /* bytes kept for this client while it holds less */
    int reclaim_order; /* asked to give back in rising order; negative: never asked */
    /* Give back about `wanted` bytes by tp_mem_free. Called without the broker's lock, on the thread that
     * asked for memory, never nested. Returns the bytes it believes it gave back (used for the report only). */
    uint64_t (*reclaim)(void *ctx, uint64_t wanted);
    void *ctx;
} tp_client_info;

typedef struct tp_client_use {
    const char *name;
    uint64_t bytes, peak, floor, reclaimed;
    tp_tables tables; /* estimated: blocks that share 2 MiB of address space cost less */
    uint32_t blocks;
} tp_client_use;

typedef struct tp_mem_report {
    tp_pressure pressure;
    tp_mem_totals totals;       /* as the platform measures it now */
    uint64_t reserve;           /* bytes held back for the end of the session */
    uint64_t growth_per_second; /* measured */
    uint64_t seconds_left;      /* until empty at that growth; UINT64_MAX when memory does not grow */
    uint64_t refused_bytes;     /* the request that ended the session */
    tp_client refused_client;
    tp_status refused_status;
    int client_count;
    tp_client_use clients[TP_MEM_CLIENTS];
} tp_mem_report;

typedef struct tp_mem_slot {
    void *address;
    uint64_t bytes, token;
    uint32_t next_free;
    int8_t client;
    uint8_t large;
} tp_mem_slot;

typedef struct tp_mem_config {
    tp_mem_backend backend;
    tp_mem_slot *slots; /* the ledger's own storage, so that counting never needs memory */
    uint32_t slot_count;
    uint64_t reserve_bytes; /* 0: 1/256 of the pool, at least 2 MiB */
    uint32_t tight_seconds; /* 0: 30 */
    uint32_t critical_seconds; /* 0: 5 */
    uint64_t (*now_ms)(void *ctx); /* NULL: the monotonic clock */
    void *now_ctx;
    /* Called once, without the lock, after the reserve was given back: write the report, tell the user,
     * leave. The broker refuses everything from then on. */
    void (*on_end)(void *ctx, const tp_mem_report *report);
    void *end_ctx;
} tp_mem_config;

typedef struct tp_mem {
    pthread_mutex_t lock;
    pthread_mutex_t reclaim_lock;
    tp_mem_config config;
    uint32_t first_free, live;
    int client_count;
    struct {
        tp_client_info info;
        tp_client_use use;
    } clients[TP_MEM_CLIENTS];
    void *reserve;
    uint64_t reserve_token;
    uint64_t held;
    uint64_t sample_ms, sample_held, growth;
    int ended;
    tp_mem_report end_report;
} tp_mem;

tp_status tp_mem_open(tp_mem *mem, const tp_mem_config *config);
/* Returns TP_ERR_INVALID and leaves everything as it is while blocks are live: a leak is an error to show. */
tp_status tp_mem_close(tp_mem *mem);

tp_status tp_mem_client(tp_mem *mem, const tp_client_info *info, tp_client *out);
/* `bytes` is rounded up to the page size; `align` 0 means one page. */
tp_status tp_mem_alloc(tp_mem *mem, tp_client client, uint64_t bytes, uint64_t align, unsigned flags,
                       tp_block *block, void **address);
tp_status tp_mem_free(tp_mem *mem, tp_block block);

/* Cheap enough for each frame. Also takes the growth sample. */
tp_pressure tp_mem_pressure(tp_mem *mem);
void tp_mem_get_report(tp_mem *mem, tp_mem_report *out);

/* Page tables that a mapping needs at most. Measured on the console: the processor's side costs one for each
 * 2 MiB of address space that holds any mapping, large pages or not; the GPU's side costs none for a whole
 * 2 MiB page. */
tp_tables tp_mem_tables_for(uint64_t bytes, int large_pages);
const char *tp_pressure_name(tp_pressure pressure);

#endif
