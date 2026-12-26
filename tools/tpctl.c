/* SPDX-License-Identifier: MIT */
/* The core from a command line: which guest runs a folder, and how the last session ended. */
#include <stdio.h>
#include <string.h>

#include "trinity/session.h"
#include "trinity/title.h"

static int usage(void)
{
    fputs("tpctl detect <folder or file>\ntpctl session <record>\n", stderr);
    return 2;
}

int main(int argc, char **argv)
{
    if (argc != 3)
        return usage();
    if (!strcmp(argv[1], "detect")) {
        tp_title title;
        tp_status status = tp_title_detect(argv[2], &title);
        if (status != TP_OK) {
            fprintf(stderr, "%s: %s\n", argv[2], tp_status_name(status));
            return 1;
        }
        printf("guest=%s\nentry=%s\n", tp_guest_kind_name(title.kind), title.entry);
        return 0;
    }
    if (!strcmp(argv[1], "session")) {
        tp_session s;
        tp_status status = tp_session_load(argv[2], &s);
        if (status != TP_OK) {
            fprintf(stderr, "%s: %s\n", argv[2], tp_status_name(status));
            return 1;
        }
        printf("guest=%s\nend=%s\n%s\n", tp_guest_kind_name(s.guest),
               s.end == TP_END_RUNNING ? "cut off (or still running)" : tp_end_name(s.end), s.detail);
        return 0;
    }
    return usage();
}
