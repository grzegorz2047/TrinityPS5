/* SPDX-License-Identifier: MIT */
/* Direct memory of the console behind the broker. Builds in CI; not run on a console yet. */
#include "mem_ps5.h"

#include "trinity/log.h"

#include <stddef.h>

int64_t sceKernelGetDirectMemorySize(void);
int32_t sceKernelAvailableDirectMemorySize(int64_t start, int64_t end, size_t align, int64_t *at, size_t *bytes);
int32_t sceKernelDirectMemoryQuery(int64_t offset, int32_t flags, void *info, size_t info_size);
int32_t sceKernelAllocateMainDirectMemory(size_t bytes, size_t align, int32_t type, int64_t *physical);
int32_t sceKernelMapDirectMemory(void **address, size_t bytes, int32_t protection, int32_t flags, int64_t physical,
                                 size_t align);
int32_t sceKernelReleaseDirectMemory(int64_t physical, size_t bytes);
int32_t sceKernelGetPageTableStats(int32_t *cpu_total, int32_t *cpu_free, int32_t *gpu_total, int32_t *gpu_free);
int32_t sceKernelMunmap(void *address, size_t bytes);

enum { MEMORY_TYPE = 0x0c, CPU_GPU_READ_WRITE = 0xf2 };

enum { MAP_ANYWHERE = 0, QUERY_NEXT = 1, KEEP_MS = 1000 };

typedef struct direct_range {
    int64_t start, end;
    int32_t type;
} direct_range;

static uint64_t not_negative(int32_t v)
{
    return v > 0 ? (uint64_t)v : 0;
}

/* The sum of the free ranges. The kernel answers for one allocation at a time, thousands of calls on a full
 * pool, so the walk is done once a second and the broker's own requests are counted in between. */
static tp_status query(void *ctx, tp_mem_totals *out)
{
    tp_ps5_memory *state = ctx;
    int64_t pool = sceKernelGetDirectMemorySize();
    if (pool <= 0)
        return TP_ERR_BACKEND;
    uint64_t now = tp_monotonic_ms();
    if (!state->walked || now - state->walked_ms >= KEEP_MS) {
        uint64_t sum = 0;
        int64_t at = 0;
        while (at < pool) {
            direct_range r = {0, 0, 0};
            if (sceKernelDirectMemoryQuery(at, QUERY_NEXT, &r, sizeof(r)) != 0 || r.end <= at)
                break;
            if (r.start > at)
                sum += (uint64_t)(r.start - at);
            at = r.end;
        }
        if (at < pool)
            sum += (uint64_t)(pool - at);
        state->free_bytes = sum;
        state->walked = 1;
        state->walked_ms = now;
    }
    *out = (tp_mem_totals){.bytes_total = (uint64_t)pool, .bytes_free = state->free_bytes};
    /* Asked for each time: one call, and only the kernel's number includes what the runtime and the driver
     * map beside the broker. */
    int32_t cpu_total = 0, cpu_free = 0, gpu_total = 0, gpu_free = 0;
    if (sceKernelGetPageTableStats(&cpu_total, &cpu_free, &gpu_total, &gpu_free) == 0) {
        out->tables_total = (tp_tables){.cpu = not_negative(cpu_total), .gpu = not_negative(gpu_total)};
        out->tables_free = (tp_tables){.cpu = not_negative(cpu_free), .gpu = not_negative(gpu_free)};
    }
    return TP_OK;
}

static tp_status map(void *ctx, uint64_t bytes, uint64_t align, int large, void **address, uint64_t *token)
{
    (void)large; /* the alignment says it: the kernel uses 2 MiB pages where both addresses allow it */
    tp_ps5_memory *state = ctx;
    int64_t physical = 0;
    void *at = NULL;
    if (sceKernelAllocateMainDirectMemory(bytes, align, MEMORY_TYPE, &physical) != 0) {
        state->walked = 0; /* others take memory too: look again before the next answer */
        return TP_ERR_NO_MEMORY;
    }
    /* The bytes are there, so a refusal here is about address space or page tables. */
    if (sceKernelMapDirectMemory(&at, bytes, CPU_GPU_READ_WRITE, MAP_ANYWHERE, physical, align) != 0) {
        sceKernelReleaseDirectMemory(physical, bytes);
        return TP_ERR_NO_TABLES;
    }
    state->free_bytes -= bytes < state->free_bytes ? bytes : state->free_bytes;
    *address = at;
    *token = (uint64_t)physical;
    return TP_OK;
}

static tp_status unmap(void *ctx, void *address, uint64_t bytes, uint64_t token)
{
    tp_ps5_memory *state = ctx;
    if (sceKernelMunmap(address, bytes) != 0)
        return TP_ERR_BACKEND;
    /* Released memory that the GPU still reads would be a fault of the caller: it waits for the GPU first. */
    if (sceKernelReleaseDirectMemory((int64_t)token, bytes) != 0)
        return TP_ERR_BACKEND;
    state->free_bytes += bytes;
    return TP_OK;
}

tp_mem_backend tp_ps5_mem_backend(tp_ps5_memory *state)
{
    return (tp_mem_backend){.ctx = state, .query = query, .map = map, .unmap = unmap};
}
