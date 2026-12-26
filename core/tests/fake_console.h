/* SPDX-License-Identifier: MIT */
/* A console that only counts: direct memory of any size without needing it on the PC. */
#ifndef TRINITY_FAKE_CONSOLE_H
#define TRINITY_FAKE_CONSOLE_H

#include "trinity/mem.h"

typedef struct fake_console {
    tp_mem_totals totals;
    uint64_t largest_piece; /* 0: no fragmentation */
    uint64_t next;
    unsigned maps, unmaps;
    int refuse_unmap;
} fake_console;

static tp_status fake_query(void *ctx, tp_mem_totals *out)
{
    *out = ((fake_console *)ctx)->totals;
    return TP_OK;
}

static tp_status fake_map(void *ctx, uint64_t bytes, uint64_t align, int large, void **address, uint64_t *token)
{
    fake_console *c = ctx;
    tp_tables tables = tp_mem_tables_for(bytes, large), *left = &c->totals.tables_free;
    if (bytes > c->totals.bytes_free || (c->largest_piece && bytes > c->largest_piece))
        return TP_ERR_NO_MEMORY;
    if (c->totals.tables_total.cpu && (tables.cpu > left->cpu || tables.gpu > left->gpu))
        return TP_ERR_NO_TABLES;
    c->next = (c->next + align - 1) / align * align;
    *address = (void *)(uintptr_t)(0x1000000000ull + c->next);
    *token = tables.cpu << 32 | tables.gpu;
    c->next += bytes;
    c->totals.bytes_free -= bytes;
    if (c->totals.tables_total.cpu) {
        left->cpu -= tables.cpu;
        left->gpu -= tables.gpu;
    }
    c->maps++;
    return TP_OK;
}

static tp_status fake_unmap(void *ctx, void *address, uint64_t bytes, uint64_t token)
{
    fake_console *c = ctx;
    if (!address || c->refuse_unmap)
        return TP_ERR_BACKEND;
    c->totals.bytes_free += bytes;
    if (c->totals.tables_total.cpu) {
        c->totals.tables_free.cpu += token >> 32;
        c->totals.tables_free.gpu += (uint32_t)token;
    }
    c->unmaps++;
    return TP_OK;
}

static tp_mem_backend fake_backend(fake_console *c)
{
    return (tp_mem_backend){.ctx = c, .query = fake_query, .map = fake_map, .unmap = fake_unmap};
}

#endif
