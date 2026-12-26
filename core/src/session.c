/* SPDX-License-Identifier: MIT */
#include "trinity/session.h"

#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#define flush_to_disk(f) _commit(_fileno(f))
#define move_over(a, b) (MoveFileExA((a), (b), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ? 0 : -1)
#else
#include <unistd.h>
#define flush_to_disk(f) fsync(fileno(f))
#define move_over(a, b) rename((a), (b))
#endif

static const char *const end_names[] = {"running", "finished", "user", "no-memory", "gpu-lost", "guest-error"};

const char *tp_end_name(tp_end end)
{
    return (unsigned)end < sizeof(end_names) / sizeof(end_names[0]) ? end_names[end] : "?";
}

/* One field is one line, so a line break in a value would forge the next field. */
static void put_text(FILE *f, const char *name, const char *value)
{
    fprintf(f, "%s=", name);
    for (; *value; value++)
        fputc(*value == '\n' || *value == '\r' ? ' ' : *value, f);
    fputc('\n', f);
}

tp_status tp_session_save(const char *path, const tp_session *session)
{
    char next[1024];
    if (!path || !session)
        return TP_ERR_INVALID;
    int n = snprintf(next, sizeof(next), "%s.new", path);
    if (n < 0 || (size_t)n >= sizeof(next))
        return TP_ERR_INVALID;
    FILE *f = fopen(next, "wb");
    if (!f)
        return TP_ERR_IO;
    fprintf(f, "trinity-session=1\nid=%" PRIu64 "\n", session->id);
    put_text(f, "guest", tp_guest_kind_name(session->guest));
    put_text(f, "end", tp_end_name(session->end));
    put_text(f, "build", session->build);
    put_text(f, "detail", session->detail);
    fputs("complete=1\n", f);
    int bad = fflush(f) != 0 || ferror(f) || flush_to_disk(f) != 0;
    bad |= fclose(f) != 0;
    if (bad || move_over(next, path) != 0) {
        remove(next);
        return TP_ERR_IO;
    }
    return TP_OK;
}

tp_status tp_session_load(const char *path, tp_session *out)
{
    if (!path || !out)
        return TP_ERR_INVALID;
    memset(out, 0, sizeof(*out));
    errno = 0;
    FILE *f = fopen(path, "rb");
    if (!f)
        return errno == ENOENT ? TP_ERR_NOT_FOUND : TP_ERR_IO;
    char line[256];
    int known = 0, complete = 0;
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *value = strchr(line, '=');
        if (!value)
            continue;
        *value++ = '\0';
        if (!strcmp(line, "trinity-session"))
            known = !strcmp(value, "1");
        else if (!strcmp(line, "complete"))
            complete = !strcmp(value, "1");
        else if (!strcmp(line, "id"))
            out->id = strtoull(value, NULL, 10);
        else if (!strcmp(line, "guest")) {
            for (int k = TP_GUEST_NONE; k <= TP_GUEST_WINDOWS; k++)
                if (!strcmp(value, tp_guest_kind_name((tp_guest_kind)k)))
                    out->guest = (tp_guest_kind)k;
        } else if (!strcmp(line, "end")) {
            for (int e = TP_END_RUNNING; e <= TP_END_GUEST_ERROR; e++)
                if (!strcmp(value, tp_end_name((tp_end)e)))
                    out->end = (tp_end)e;
        } else if (!strcmp(line, "build"))
            snprintf(out->build, sizeof(out->build), "%.*s", (int)sizeof(out->build) - 1, value);
        else if (!strcmp(line, "detail"))
            snprintf(out->detail, sizeof(out->detail), "%.*s", (int)sizeof(out->detail) - 1, value);
    }
    fclose(f);
    return known && complete ? TP_OK : TP_ERR_IO;
}
