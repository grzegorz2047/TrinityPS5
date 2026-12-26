/* SPDX-License-Identifier: MIT */
/* Which guest runs a title: decided from the files of the title, never from its name. */
#ifndef TRINITY_TITLE_H
#define TRINITY_TITLE_H

#include "trinity/status.h"

typedef enum tp_guest_kind {
    TP_GUEST_NONE = 0,
    TP_GUEST_XBOX,        /* original Xbox: XBE */
    TP_GUEST_XBOX360,     /* XEX2 or an STFS package */
    TP_GUEST_XBOX_SERIES, /* Xbox One / Series: a folder with MicrosoftGame.config */
    TP_GUEST_WINDOWS      /* PE executable */
} tp_guest_kind;

typedef struct tp_title {
    tp_guest_kind kind;
    char entry[512]; /* file to start, relative to the folder; "" when the guest reads the config itself */
} tp_title;

/* The guest for the first bytes of one file. `size` may be anything, 0 included. */
tp_guest_kind tp_title_kind_of_bytes(const unsigned char *bytes, unsigned long size);

/* `path` is a folder or a single file. TP_ERR_NOT_FOUND: nothing in it that a guest can start. */
tp_status tp_title_detect(const char *path, tp_title *out);

const char *tp_guest_kind_name(tp_guest_kind kind);

#endif
