/* SPDX-License-Identifier: MIT */
#include "check.h"
#include "trinity/log.h"
#include "trinity/session.h"
#include "trinity/title.h"

#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#else
#define make_dir(p) mkdir(p, 0755)
#endif

static uint64_t clock_ms;
static uint64_t now(void *ctx)
{
    (void)ctx;
    return clock_ms;
}

static void put(const char *path, const char *bytes)
{
    FILE *f = fopen(path, "wb");
    CHECK(f && fwrite(bytes, 1, strlen(bytes), f) == strlen(bytes));
    fclose(f);
}

static char text[1 << 20];
static size_t slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    size_t n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[n] = '\0';
    return n;
}

static void titles_go_to_their_guest(void)
{
    tp_title t;
    make_dir("t-empty");
    CHECK(tp_title_detect("t-empty", &t) == TP_ERR_NOT_FOUND && t.kind == TP_GUEST_NONE);
    CHECK(tp_title_detect("t-missing", &t) == TP_ERR_NOT_FOUND);

    make_dir("t-360");
    put("t-360/default.xex", "XEX2....");
    put("t-360/another.xex", "XEX2....");
    put("t-360/tool.exe", "MZ......");
    CHECK(tp_title_detect("t-360", &t) == TP_OK && t.kind == TP_GUEST_XBOX360 && !strcmp(t.entry, "default.xex"));

    make_dir("t-xbox");
    put("t-xbox/Default.XBE", "XBEH....");
    CHECK(tp_title_detect("t-xbox", &t) == TP_OK && t.kind == TP_GUEST_XBOX && !strcmp(t.entry, "Default.XBE"));

    make_dir("t-series");
    put("t-series/game.exe", "MZ......");
    put("t-series/MicrosoftGame.config", "<Game/>");
    CHECK(tp_title_detect("t-series", &t) == TP_OK && t.kind == TP_GUEST_XBOX_SERIES && !t.entry[0]);

    make_dir("t-win");
    put("t-win/unins000.exe", "MZ......");
    put("t-win/zeta.exe", "MZ......");
    put("t-win/alpha.exe", "MZ......");
    put("t-win/engine.dll", "MZ......");
    CHECK(tp_title_detect("t-win", &t) == TP_OK && t.kind == TP_GUEST_WINDOWS && !strcmp(t.entry, "alpha.exe"));

    /* The name says one thing, the bytes another: the bytes win. */
    make_dir("t-fake");
    put("t-fake/default.xex", "nothing");
    CHECK(tp_title_detect("t-fake", &t) == TP_ERR_NOT_FOUND);
    CHECK(tp_title_detect("t-360/default.xex", &t) == TP_OK && t.kind == TP_GUEST_XBOX360);
    CHECK(tp_title_kind_of_bytes(NULL, 0) == TP_GUEST_NONE);
    CHECK(tp_title_kind_of_bytes((const unsigned char *)"LI", 2) == TP_GUEST_NONE);
}

static void the_first_lines_survive_a_flood(void)
{
    tp_log log;
    clock_ms = 0;
    tp_log_config config = {.path = "flood", .head_bytes = 4096, .tail_bytes = 4096, .per_second = 5, .now_ms = now};
    CHECK(tp_log_open(&log, &config) == TP_OK);
    tp_logf(&log, TP_ERROR, "mem", "the cause: %d MB free", 0);
    for (int i = 0; i < 1000000; i++) {
        clock_ms = (uint64_t)i / 100; /* 100,000 lines a second for 10 s */
        tp_logf(&log, TP_ERROR, "wine", "fault at %x", i);
    }
    tp_logf(&log, TP_INFO, "end", "last");
    tp_log_close(&log);
    CHECK(slurp("flood.log") <= 4096);
    CHECK(strstr(text, "the cause: 0 MB free"));
    CHECK(strstr(text, "99995 more lines like this left out"));
    /* The tail may or may not exist; the last line is in one of the two. */
    if (!strstr(text, "last"))
        CHECK(slurp("flood.tail.log") && strstr(text, "last"));
}

static void a_long_log_keeps_its_head_and_its_newest_part(void)
{
    tp_log log;
    clock_ms = 0;
    tp_log_config config = {.path = "long", .head_bytes = 1000, .tail_bytes = 1000, .per_second = 1, .now_ms = now};
    CHECK(tp_log_open(&log, &config) == TP_OK);
    for (int i = 0; i < 500; i++) {
        clock_ms += 1000;
        tp_logf(&log, TP_INFO, "step", "number %d", i);
    }
    tp_log_close(&log);
    CHECK(slurp("long.log") <= 1000 && strstr(text, "number 0\n"));
    CHECK(slurp("long.tail.log") <= 1000 && strstr(text, "number 499\n"));
    CHECK(slurp("long.tail-1.log") <= 1000 && slurp("long.tail-1.log") > 500);
}

static void a_session_record_is_whole_or_absent(void)
{
    remove("session.txt");
    tp_session s = {.id = 12345678901ull, .guest = TP_GUEST_XBOX360, .end = TP_END_RUNNING, .build = "abc"}, r;
    CHECK(tp_session_load("session.txt", &r) == TP_ERR_NOT_FOUND);
    CHECK(tp_session_save("session.txt", &s) == TP_OK);
    CHECK(tp_session_load("session.txt", &r) == TP_OK && r.end == TP_END_RUNNING); /* = cut off */
    s.end = TP_END_NO_MEMORY;
    strcpy(s.detail, "driver asked for 10 MB\nend=finished");
    CHECK(tp_session_save("session.txt", &s) == TP_OK);
    CHECK(tp_session_load("session.txt", &r) == TP_OK);
    CHECK(r.id == s.id && r.guest == s.guest && r.end == TP_END_NO_MEMORY && !strcmp(r.build, "abc"));
    CHECK(!strcmp(r.detail, "driver asked for 10 MB end=finished"));
    put("session.txt", "");
    CHECK(tp_session_load("session.txt", &r) == TP_ERR_IO); /* the 0-byte file of a power cut */
    put("session.txt", "trinity-session=1\nid=1\nend=finished\n");
    CHECK(tp_session_load("session.txt", &r) == TP_ERR_IO);
    CHECK(tp_session_save("no-such-folder/session.txt", &s) == TP_ERR_IO);
}

int main(void)
{
    RUN(titles_go_to_their_guest);
    RUN(the_first_lines_survive_a_flood);
    RUN(a_long_log_keeps_its_head_and_its_newest_part);
    RUN(a_session_record_is_whole_or_absent);
    return DONE();
}
