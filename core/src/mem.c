/* SPDX-License-Identifier: MIT */
#include "trinity/mem.h"

#include <string.h>

#include "trinity/log.h"

#define SAMPLE_MS 1000u

const char *tp_pressure_name(tp_pressure pressure)
{
    switch (pressure) {
    case TP_MEM_EASY: return "easy";
    case TP_MEM_TIGHT: return "tight";
    case TP_MEM_CRITICAL: return "critical";
    case TP_MEM_ENDED: return "ended";
    }
    return "?";
}

tp_tables tp_mem_tables_for(uint64_t bytes, int large_pages)
{
    uint64_t begun = bytes / TP_MEM_LARGE_PAGE + (bytes % TP_MEM_LARGE_PAGE != 0);
    return (tp_tables){.cpu = begun, .gpu = large_pages ? 0 : begun};
}

static uint64_t missing(uint64_t total, uint64_t left, uint64_t needed)
{
    return total && needed > left ? needed - left : 0;
}

/* Less than 1/part of one of the two pools is left. */
static int tables_below(const tp_mem_totals *t, uint64_t part)
{
    return (t->tables_total.cpu && t->tables_free.cpu < t->tables_total.cpu / part) ||
           (t->tables_total.gpu && t->tables_free.gpu < t->tables_total.gpu / part);
}

static uint64_t mem_now(tp_mem *mem)
{
    return mem->config.now_ms ? mem->config.now_ms(mem->config.now_ctx) : tp_monotonic_ms();
}

static int is_power_of_two(uint64_t v)
{
    return v && !(v & (v - 1));
}

/* Bytes promised to clients that hold less than their floor, `except` left out. */
static uint64_t floors_open(const tp_mem *mem, tp_client except)
{
    uint64_t sum = 0;
    for (int i = 0; i < mem->client_count; i++)
        if (i != except && mem->clients[i].use.bytes < mem->clients[i].info.floor)
            sum += mem->clients[i].info.floor - mem->clients[i].use.bytes;
    return sum;
}

tp_status tp_mem_open(tp_mem *mem, const tp_mem_config *config)
{
    if (!mem || !config || !config->slots || config->slot_count < 2 || !config->backend.query ||
        !config->backend.map || !config->backend.unmap)
        return TP_ERR_INVALID;
    memset(mem, 0, sizeof(*mem));
    mem->config = *config;
    if (!mem->config.tight_seconds)
        mem->config.tight_seconds = 30;
    if (!mem->config.critical_seconds)
        mem->config.critical_seconds = 5;

    tp_mem_totals totals;
    tp_status status = config->backend.query(config->backend.ctx, &totals);
    if (status != TP_OK)
        return status;
    if (!mem->config.reserve_bytes) {
        mem->config.reserve_bytes = totals.bytes_total / 256;
        if (mem->config.reserve_bytes < TP_MEM_LARGE_PAGE)
            mem->config.reserve_bytes = TP_MEM_LARGE_PAGE;
    }
    mem->config.reserve_bytes =
        (mem->config.reserve_bytes + TP_MEM_LARGE_PAGE - 1) / TP_MEM_LARGE_PAGE * TP_MEM_LARGE_PAGE;
    status = config->backend.map(config->backend.ctx, mem->config.reserve_bytes, TP_MEM_LARGE_PAGE, 1,
                                 &mem->reserve, &mem->reserve_token);
    if (status != TP_OK)
        return status;

    /* Slot 0 stays unused, so that 0 is never a live block. */
    for (uint32_t i = 0; i < config->slot_count; i++) {
        mem->config.slots[i] = (tp_mem_slot){0};
        mem->config.slots[i].client = -1;
        mem->config.slots[i].next_free = i + 1 < config->slot_count ? i + 1 : 0;
    }
    mem->first_free = 1;
    mem->sample_ms = mem_now(mem);
    if (pthread_mutex_init(&mem->lock, NULL) != 0 || pthread_mutex_init(&mem->reclaim_lock, NULL) != 0) {
        config->backend.unmap(config->backend.ctx, mem->reserve, mem->config.reserve_bytes, mem->reserve_token);
        return TP_ERR_BACKEND;
    }
    return TP_OK;
}

tp_status tp_mem_close(tp_mem *mem)
{
    if (!mem)
        return TP_ERR_INVALID;
    pthread_mutex_lock(&mem->lock);
    if (mem->live) {
        pthread_mutex_unlock(&mem->lock);
        return TP_ERR_INVALID;
    }
    if (mem->reserve)
        mem->config.backend.unmap(mem->config.backend.ctx, mem->reserve, mem->config.reserve_bytes,
                                  mem->reserve_token);
    mem->reserve = NULL;
    pthread_mutex_unlock(&mem->lock);
    pthread_mutex_destroy(&mem->lock);
    pthread_mutex_destroy(&mem->reclaim_lock);
    return TP_OK;
}

tp_status tp_mem_client(tp_mem *mem, const tp_client_info *info, tp_client *out)
{
    if (!mem || !info || !info->name || !out || (info->reclaim_order >= 0 && !info->reclaim))
        return TP_ERR_INVALID;
    tp_mem_totals totals;
    pthread_mutex_lock(&mem->lock);
    tp_status status = mem->config.backend.query(mem->config.backend.ctx, &totals);
    if (status != TP_OK) {
        /* nothing to count with */
    } else if (mem->client_count == TP_MEM_CLIENTS) {
        status = TP_ERR_FULL;
    } else if (info->floor > totals.bytes_free || floors_open(mem, -1) > totals.bytes_free - info->floor) {
        /* A floor that cannot be kept is refused now, not found out in the middle of a session. */
        status = TP_ERR_NO_MEMORY;
    } else {
        tp_client c = mem->client_count++;
        mem->clients[c].info = *info;
        mem->clients[c].use = (tp_client_use){.name = info->name, .floor = info->floor};
        *out = c;
    }
    pthread_mutex_unlock(&mem->lock);
    return status;
}

static void sample(tp_mem *mem)
{
    uint64_t now = mem_now(mem), dt = now - mem->sample_ms;
    if (dt < SAMPLE_MS)
        return;
    uint64_t up = mem->held > mem->sample_held ? (mem->held - mem->sample_held) * 1000 / dt : 0;
    /* A long pause has no news about the old growth: weigh by how many samples it stands for. */
    if (dt >= 8 * SAMPLE_MS)
        mem->growth = up;
    else
        mem->growth = (mem->growth * 3 + up) / 4;
    mem->sample_ms = now;
    mem->sample_held = mem->held;
}

static void fill_report(tp_mem *mem, const tp_mem_totals *totals, tp_mem_report *out)
{
    memset(out, 0, sizeof(*out));
    out->totals = *totals;
    out->reserve = mem->reserve ? mem->config.reserve_bytes : 0;
    out->growth_per_second = mem->growth;
    out->seconds_left = mem->growth ? totals->bytes_free / mem->growth : UINT64_MAX;
    out->client_count = mem->client_count;
    out->refused_client = -1;
    for (int i = 0; i < mem->client_count; i++)
        out->clients[i] = mem->clients[i].use;
    if (mem->ended)
        out->pressure = TP_MEM_ENDED;
    else if (out->seconds_left < mem->config.critical_seconds || totals->bytes_free < mem->config.reserve_bytes ||
             tables_below(totals, 64))
        out->pressure = TP_MEM_CRITICAL;
    else if (out->seconds_left < mem->config.tight_seconds || tables_below(totals, 16))
        out->pressure = TP_MEM_TIGHT;
    else
        out->pressure = TP_MEM_EASY;
}

/* One try. Called with the lock held. `short_by` says how many bytes are missing on a refusal for bytes. */
static tp_status try_alloc(tp_mem *mem, tp_client client, uint64_t bytes, uint64_t align, int large,
                           tp_block *block, void **address, uint64_t *short_by)
{
    *short_by = 0;
    if (mem->ended)
        return TP_ERR_NO_MEMORY;
    if (!mem->first_free)
        return TP_ERR_FULL;
    tp_mem_totals totals;
    tp_status status = mem->config.backend.query(mem->config.backend.ctx, &totals);
    if (status != TP_OK)
        return status;
    uint64_t kept = floors_open(mem, client);
    uint64_t usable = totals.bytes_free > kept ? totals.bytes_free - kept : 0;
    if (bytes > usable) {
        *short_by = bytes - usable;
        return TP_ERR_NO_MEMORY;
    }
    tp_tables tables = tp_mem_tables_for(bytes, large);
    uint64_t cpu = missing(totals.tables_total.cpu, totals.tables_free.cpu, tables.cpu);
    uint64_t gpu = missing(totals.tables_total.gpu, totals.tables_free.gpu, tables.gpu);
    if (cpu || gpu) {
        *short_by = (cpu > gpu ? cpu : gpu) * TP_MEM_LARGE_PAGE;
        return TP_ERR_NO_TABLES;
    }

    void *at = NULL;
    uint64_t token = 0;
    status = mem->config.backend.map(mem->config.backend.ctx, bytes, align, large, &at, &token);
    if (status != TP_OK) {
        /* Enough in sum but not in one piece: giving back may still help. */
        *short_by = status == TP_ERR_NO_MEMORY || status == TP_ERR_NO_TABLES ? bytes : 0;
        return status;
    }
    uint32_t i = mem->first_free;
    tp_mem_slot *slot = &mem->config.slots[i];
    mem->first_free = slot->next_free;
    *slot = (tp_mem_slot){.address = at, .bytes = bytes, .token = token, .client = (int8_t)client,
                          .large = (uint8_t)large};
    mem->live++;
    mem->held += bytes;
    tp_client_use *use = &mem->clients[client].use;
    use->bytes += bytes;
    use->tables.cpu += tables.cpu;
    use->tables.gpu += tables.gpu;
    use->blocks++;
    if (use->bytes > use->peak)
        use->peak = use->bytes;
    sample(mem);
    *block = i;
    *address = at;
    return TP_OK;
}

/* The client that is asked after `done` clients were asked already, or -1. */
static tp_client next_to_ask(tp_mem *mem, unsigned asked)
{
    tp_client best = -1;
    for (int i = 0; i < mem->client_count; i++)
        if (mem->clients[i].info.reclaim_order >= 0 && !(asked & (1u << i)) &&
            (best < 0 || mem->clients[i].info.reclaim_order < mem->clients[best].info.reclaim_order))
            best = i;
    return best;
}

tp_status tp_mem_alloc(tp_mem *mem, tp_client client, uint64_t bytes, uint64_t align, unsigned flags,
                       tp_block *block, void **address)
{
    int large = (flags & TP_MEM_LARGE_PAGES) != 0;
    uint64_t page = large ? TP_MEM_LARGE_PAGE : TP_MEM_SMALL_PAGE, short_by;
    if (!mem || !block || !address || !bytes || bytes > UINT64_MAX - page || (align && !is_power_of_two(align)))
        return TP_ERR_INVALID;
    *block = 0;
    *address = NULL;
    bytes = (bytes + page - 1) / page * page;
    if (align < page)
        align = page;

    pthread_mutex_lock(&mem->lock);
    if (client < 0 || client >= mem->client_count) {
        pthread_mutex_unlock(&mem->lock);
        return TP_ERR_INVALID;
    }
    tp_status status = try_alloc(mem, client, bytes, align, large, block, address, &short_by);
    pthread_mutex_unlock(&mem->lock);
    if (status == TP_OK || (status != TP_ERR_NO_MEMORY && status != TP_ERR_NO_TABLES))
        return status;

    /* One thread at a time asks for memory back; the others wait here and then find what it freed. */
    pthread_mutex_lock(&mem->reclaim_lock);
    pthread_mutex_lock(&mem->lock);
    status = try_alloc(mem, client, bytes, align, large, block, address, &short_by);
    unsigned asked = 0;
    while (status != TP_OK && short_by && !mem->ended) {
        tp_client from = next_to_ask(mem, asked);
        if (from < 0)
            break;
        asked |= 1u << from;
        tp_client_info info = mem->clients[from].info;
        uint64_t before = mem->clients[from].use.bytes;
        pthread_mutex_unlock(&mem->lock);
        info.reclaim(info.ctx, short_by);
        pthread_mutex_lock(&mem->lock);
        /* Counted from the ledger, not from what the client says. */
        uint64_t after = mem->clients[from].use.bytes;
        if (after < before)
            mem->clients[from].use.reclaimed += before - after;
        status = try_alloc(mem, client, bytes, align, large, block, address, &short_by);
    }

    int end = status != TP_OK && (flags & TP_MEM_REQUIRED) && !mem->ended;
    if (end) {
        tp_mem_totals totals = {0};
        mem->config.backend.query(mem->config.backend.ctx, &totals);
        mem->ended = 1;
        fill_report(mem, &totals, &mem->end_report);
        mem->end_report.refused_bytes = bytes;
        mem->end_report.refused_client = client;
        mem->end_report.refused_status = status;
        mem->config.backend.unmap(mem->config.backend.ctx, mem->reserve, mem->config.reserve_bytes,
                                  mem->reserve_token);
        mem->reserve = NULL;
    }
    pthread_mutex_unlock(&mem->lock);
    pthread_mutex_unlock(&mem->reclaim_lock);
    if (end && mem->config.on_end)
        mem->config.on_end(mem->config.end_ctx, &mem->end_report);
    return status;
}

tp_status tp_mem_free(tp_mem *mem, tp_block block)
{
    if (!mem)
        return TP_ERR_INVALID;
    pthread_mutex_lock(&mem->lock);
    if (!block || block >= mem->config.slot_count || mem->config.slots[block].client < 0) {
        pthread_mutex_unlock(&mem->lock);
        return TP_ERR_INVALID;
    }
    tp_mem_slot *slot = &mem->config.slots[block];
    tp_status status =
        mem->config.backend.unmap(mem->config.backend.ctx, slot->address, slot->bytes, slot->token);
    if (status == TP_OK) { /* refused by the platform: the memory is still held, so it is still counted */
        tp_client_use *use = &mem->clients[slot->client].use;
        use->bytes -= slot->bytes;
        tp_tables tables = tp_mem_tables_for(slot->bytes, slot->large);
        use->tables.cpu -= tables.cpu;
        use->tables.gpu -= tables.gpu;
        use->blocks--;
        mem->held -= slot->bytes;
        mem->live--;
        *slot = (tp_mem_slot){.client = -1, .next_free = mem->first_free};
        mem->first_free = block;
        sample(mem);
    }
    pthread_mutex_unlock(&mem->lock);
    return status;
}

void tp_mem_get_report(tp_mem *mem, tp_mem_report *out)
{
    pthread_mutex_lock(&mem->lock);
    if (mem->ended) {
        *out = mem->end_report;
    } else {
        tp_mem_totals totals = {0};
        mem->config.backend.query(mem->config.backend.ctx, &totals);
        sample(mem);
        fill_report(mem, &totals, out);
    }
    pthread_mutex_unlock(&mem->lock);
}

tp_pressure tp_mem_pressure(tp_mem *mem)
{
    tp_mem_report report;
    tp_mem_get_report(mem, &report);
    return report.pressure;
}
