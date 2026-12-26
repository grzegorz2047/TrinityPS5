/* SPDX-License-Identifier: MIT */
#include "check.h"
#include "fake_console.h"

#include <string.h>

#define MB (1024ull * 1024ull)

static uint64_t clock_ms;
static uint64_t now(void *ctx)
{
    (void)ctx;
    return clock_ms;
}

static tp_mem_slot slots[4096];
static tp_mem mem;
static fake_console console;
static int ends;
static tp_mem_report last_end;

static void on_end(void *ctx, const tp_mem_report *report)
{
    (void)ctx;
    ends++;
    last_end = *report;
}

static void open_console(uint64_t mb, uint64_t tables)
{
    memset(&console, 0, sizeof(console));
    console.totals = (tp_mem_totals){mb * MB, mb * MB, {tables, tables}, {tables, tables}};
    clock_ms = 1000;
    ends = 0;
    tp_mem_config config = {.backend = fake_backend(&console), .slots = slots, .slot_count = 4096,
                            .reserve_bytes = 2 * MB, .now_ms = now, .on_end = on_end};
    CHECK(tp_mem_open(&mem, &config) == TP_OK);
}

static tp_client plain(const char *name, uint64_t floor_mb)
{
    tp_client c = -1;
    tp_client_info info = {.name = name, .floor = floor_mb * MB, .reclaim_order = -1};
    CHECK(tp_mem_client(&mem, &info, &c) == TP_OK);
    return c;
}

static tp_status take(tp_client c, uint64_t mb, unsigned flags, tp_block *block)
{
    void *at;
    return tp_mem_alloc(&mem, c, mb * MB, 0, flags, block, &at);
}

static void counts_bytes_and_tables(void)
{
    open_console(64, 100);
    tp_client c = plain("driver", 0);
    tp_block small, large, odd;
    void *at;
    CHECK(take(c, 5, 0, &small) == TP_OK);
    CHECK(take(c, 4, TP_MEM_LARGE_PAGES, &large) == TP_OK);
    CHECK(tp_mem_alloc(&mem, c, 1, 0, 0, &odd, &at) == TP_OK);
    tp_mem_report r;
    tp_mem_get_report(&mem, &r);
    CHECK(r.clients[c].bytes == 9 * MB + TP_MEM_SMALL_PAGE);
    CHECK(r.clients[c].tables.cpu == 3 + 2 + 1); /* large pages do not help the processor */
    CHECK(r.clients[c].tables.gpu == 3 + 0 + 1);
    CHECK(r.clients[c].blocks == 3);
    CHECK(tp_mem_close(&mem) == TP_ERR_INVALID); /* a leak is shown */
    CHECK(tp_mem_free(&mem, small) == TP_OK);
    CHECK(tp_mem_free(&mem, small) == TP_ERR_INVALID); /* twice */
    CHECK(tp_mem_free(&mem, 0) == TP_ERR_INVALID);
    CHECK(tp_mem_free(&mem, large) == TP_OK);
    CHECK(tp_mem_free(&mem, odd) == TP_OK);
    tp_mem_get_report(&mem, &r);
    CHECK(r.clients[c].bytes == 0 && r.clients[c].tables.cpu == 0 && r.clients[c].tables.gpu == 0 && r.clients[c].peak == 9 * MB + TP_MEM_SMALL_PAGE);
    CHECK(tp_mem_close(&mem) == TP_OK);
    CHECK(console.totals.bytes_free == console.totals.bytes_total && console.totals.tables_free.cpu == 100 &&
          console.totals.tables_free.gpu == 100);
}

static void bad_requests_change_nothing(void)
{
    open_console(64, 0);
    tp_client c = plain("guest", 0);
    tp_block b;
    void *at;
    CHECK(tp_mem_alloc(&mem, c, 0, 0, 0, &b, &at) == TP_ERR_INVALID);
    CHECK(tp_mem_alloc(&mem, c, UINT64_MAX, 0, 0, &b, &at) == TP_ERR_INVALID);
    CHECK(tp_mem_alloc(&mem, c, MB, 3, 0, &b, &at) == TP_ERR_INVALID);
    CHECK(tp_mem_alloc(&mem, c + 1, MB, 0, 0, &b, &at) == TP_ERR_INVALID);
    CHECK(tp_mem_alloc(&mem, -1, MB, 0, 0, &b, &at) == TP_ERR_INVALID);
    CHECK(console.maps == 1);
    CHECK(tp_mem_close(&mem) == TP_OK);
}

static void a_floor_is_kept_for_its_owner(void)
{
    open_console(102, 0); /* 100 beside the reserve */
    tp_client guest = plain("guest", 0), shaders = plain("shaders", 30);
    tp_block a, b, c;
    CHECK(take(guest, 71, 0, &a) == TP_ERR_NO_MEMORY);
    CHECK(take(guest, 70, 0, &a) == TP_OK);
    CHECK(take(guest, 1, 0, &b) == TP_ERR_NO_MEMORY);
    CHECK(take(shaders, 30, 0, &c) == TP_OK);
    tp_client late;
    tp_client_info info = {.name = "late", .floor = MB, .reclaim_order = -1};
    CHECK(tp_mem_client(&mem, &info, &late) == TP_ERR_NO_MEMORY); /* a floor nobody can keep */
    CHECK(ends == 0);
}

static struct cache {
    tp_block blocks[64];
    int count, calls;
    tp_client client;
} textures, pipelines;

static uint64_t drop(void *ctx, uint64_t wanted)
{
    struct cache *cache = ctx;
    uint64_t given = 0;
    cache->calls++;
    while (cache->count && given < wanted) {
        CHECK(tp_mem_free(&mem, cache->blocks[--cache->count]) == TP_OK);
        given += MB;
    }
    return given;
}

static void fill(struct cache *cache, const char *name, int order, int mb)
{
    memset(cache, 0, sizeof(*cache));
    tp_client_info info = {.name = name, .reclaim_order = order, .reclaim = drop, .ctx = cache};
    CHECK(tp_mem_client(&mem, &info, &cache->client) == TP_OK);
    for (; cache->count < mb; cache->count++)
        CHECK(take(cache->client, 1, 0, &cache->blocks[cache->count]) == TP_OK);
}

static void clients_give_back_in_order(void)
{
    open_console(66, 0); /* 64 beside the reserve */
    tp_client guest = plain("guest", 0);
    fill(&pipelines, "pipelines", 2, 20);
    fill(&textures, "textures", 1, 30);
    tp_block b;
    CHECK(take(guest, 20, 0, &b) == TP_OK); /* 14 free: 6 from textures */
    CHECK(textures.count == 24 && textures.calls == 1 && pipelines.calls == 0);
    CHECK(take(guest, 40, 0, &b) == TP_OK); /* all textures, then 16 pipelines */
    CHECK(textures.count == 0 && pipelines.count == 4);
    tp_mem_report r;
    tp_mem_get_report(&mem, &r);
    CHECK(r.clients[textures.client].reclaimed == 30 * MB);
    CHECK(r.clients[pipelines.client].reclaimed == 16 * MB);
    CHECK(take(guest, 10, 0, &b) == TP_ERR_NO_MEMORY); /* a plain refusal is an answer */
    CHECK(ends == 0 && tp_mem_pressure(&mem) != TP_MEM_ENDED);
}

static void tables_run_out_before_bytes(void)
{
    open_console(1024, 11); /* 10 beside the reserve's */
    console.totals.tables_total.gpu = console.totals.tables_free.gpu = 1000;
    tp_client guest = plain("guest", 0);
    fill(&textures, "textures", 1, 4); /* 4 tables, 1 MB each */
    tp_block b;
    CHECK(take(guest, 12, 0, &b) == TP_OK); /* the last 6 tables of the processor */
    CHECK(textures.count == 4);
    CHECK(take(guest, 2, 0, &b) == TP_OK); /* one table, given back by the textures */
    CHECK(textures.count < 4);
    CHECK(take(guest, 200, TP_MEM_LARGE_PAGES, &b) == TP_ERR_NO_TABLES);
    CHECK(textures.count == 0 && ends == 0);
}

static void large_pages_help_where_the_gpu_is_short(void)
{
    open_console(1024, 1000);
    console.totals.tables_total.gpu = console.totals.tables_free.gpu = 3;
    tp_client guest = plain("guest", 0);
    tp_block b;
    CHECK(take(guest, 8, 0, &b) == TP_ERR_NO_TABLES);
    CHECK(take(guest, 8, TP_MEM_LARGE_PAGES, &b) == TP_OK);
    CHECK(take(guest, 6, 0, &b) == TP_OK);

    console.totals.tables_total.gpu = 1000;
    CHECK(tp_mem_pressure(&mem) == TP_MEM_CRITICAL);
}

static void the_session_ends_once_and_with_a_report(void)
{
    open_console(66, 0);
    tp_client guest = plain("guest", 0), driver = plain("driver", 0);
    tp_block b;
    CHECK(take(guest, 60, 0, &b) == TP_OK);
    CHECK(take(driver, 10, TP_MEM_REQUIRED, &b) == TP_ERR_NO_MEMORY);
    CHECK(ends == 1);
    CHECK(last_end.pressure == TP_MEM_ENDED && last_end.refused_client == driver);
    CHECK(last_end.refused_bytes == 10 * MB && last_end.refused_status == TP_ERR_NO_MEMORY);
    CHECK(last_end.clients[guest].bytes == 60 * MB);
    CHECK(console.totals.bytes_free == 6 * MB); /* the reserve is back for whoever writes the report */
    CHECK(take(driver, 1, TP_MEM_REQUIRED, &b) == TP_ERR_NO_MEMORY);
    CHECK(ends == 1 && tp_mem_pressure(&mem) == TP_MEM_ENDED);
}

static void a_broken_up_pool_also_asks_for_memory_back(void)
{
    open_console(66, 0);
    tp_client guest = plain("guest", 0);
    fill(&textures, "textures", 1, 10);
    console.largest_piece = 8 * MB;
    tp_block b;
    CHECK(take(guest, 9, 0, &b) == TP_ERR_NO_MEMORY);
    CHECK(textures.calls == 1);
    CHECK(take(guest, 8, 0, &b) == TP_OK);
}

static void memory_the_console_keeps_stays_counted(void)
{
    open_console(66, 0);
    tp_client guest = plain("guest", 0);
    tp_block b;
    CHECK(take(guest, 8, 0, &b) == TP_OK);
    console.refuse_unmap = 1;
    CHECK(tp_mem_free(&mem, b) == TP_ERR_BACKEND);
    tp_mem_report r;
    tp_mem_get_report(&mem, &r);
    CHECK(r.clients[guest].bytes == 8 * MB);
    console.refuse_unmap = 0;
    CHECK(tp_mem_free(&mem, b) == TP_OK);
}

/* The shape of the failure this broker was made for: a pool of 12464 MiB, a title that loads at a steady
 * 29 MB/s and needs more than there is. The warnings must come early enough to act on. */
static void steady_loading_is_warned_about_in_time(void)
{
    open_console(12464, 20480);
    tp_client guest = plain("guest", 0);
    tp_block b;
    CHECK(take(guest, 8000, TP_MEM_LARGE_PAGES, &b) == TP_OK);
    uint64_t tight = 0, critical = 0, end = 0;
    /* The first block is a jump, not a growth to warn about for ever. */
    for (int s = 0; s < 30; s++) {
        clock_ms += 1000;
        tp_mem_pressure(&mem);
    }
    CHECK(tp_mem_pressure(&mem) == TP_MEM_EASY);
    for (int s = 0; !end && s < 1000; s++) {
        clock_ms += 1000;
        if (take(guest, 29, TP_MEM_REQUIRED, &b) != TP_OK)
            end = clock_ms;
        tp_pressure p = tp_mem_pressure(&mem);
        if (p == TP_MEM_TIGHT && !tight)
            tight = clock_ms;
        if (p == TP_MEM_CRITICAL && !critical)
            critical = clock_ms;
    }
    CHECK(end && ends == 1);
    CHECK(tight && end - tight >= 25000 && end - tight <= 35000);
    CHECK(critical && end - critical >= 3000 && end - critical <= 10000);
}

typedef struct worker {
    pthread_t thread;
    tp_client client;
    int refused;
} worker;

static void *hammer(void *arg)
{
    worker *w = arg;
    tp_block held[32] = {0};
    for (int i = 0; i < 20000; i++) {
        int k = (i * 7) % 32;
        if (held[k]) {
            if (tp_mem_free(&mem, held[k]) != TP_OK)
                abort();
            held[k] = 0;
        } else {
            void *at;
            tp_status s = tp_mem_alloc(&mem, w->client, (1 + i % 3) * MB, 0, 0, &held[k], &at);
            if (s == TP_ERR_NO_MEMORY)
                w->refused++;
            else if (s != TP_OK)
                abort();
        }
    }
    for (int k = 0; k < 32; k++)
        if (held[k])
            tp_mem_free(&mem, held[k]);
    return NULL;
}

static void many_threads_leave_nothing_behind(void)
{
    open_console(130, 0);
    clock_ms = 0;
    worker w[4];
    for (int i = 0; i < 4; i++) {
        w[i] = (worker){.client = plain("worker", 0)};
        CHECK(pthread_create(&w[i].thread, NULL, hammer, &w[i]) == 0);
    }
    int refused = 0;
    for (int i = 0; i < 4; i++) {
        CHECK(pthread_join(w[i].thread, NULL) == 0);
        refused += w[i].refused;
    }
    CHECK(refused > 0); /* it was really short of memory */
    CHECK(tp_mem_close(&mem) == TP_OK);
    CHECK(console.totals.bytes_free == console.totals.bytes_total);
}

int main(void)
{
    RUN(counts_bytes_and_tables);
    RUN(bad_requests_change_nothing);
    RUN(a_floor_is_kept_for_its_owner);
    RUN(clients_give_back_in_order);
    RUN(tables_run_out_before_bytes);
    RUN(large_pages_help_where_the_gpu_is_short);
    RUN(the_session_ends_once_and_with_a_report);
    RUN(a_broken_up_pool_also_asks_for_memory_back);
    RUN(memory_the_console_keeps_stays_counted);
    RUN(steady_loading_is_warned_about_in_time);
    RUN(many_threads_leave_nothing_behind);
    return DONE();
}
