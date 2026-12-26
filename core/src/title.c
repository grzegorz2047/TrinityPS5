/* SPDX-License-Identifier: MIT */
#include "trinity/title.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

const char *tp_guest_kind_name(tp_guest_kind kind)
{
    switch (kind) {
    case TP_GUEST_NONE: return "none";
    case TP_GUEST_XBOX: return "xbox";
    case TP_GUEST_XBOX360: return "xbox360";
    case TP_GUEST_XBOX_SERIES: return "xbox-series";
    case TP_GUEST_WINDOWS: return "windows";
    }
    return "none";
}

tp_guest_kind tp_title_kind_of_bytes(const unsigned char *bytes, unsigned long size)
{
    if (!bytes || size < 4)
        return size >= 2 && bytes && bytes[0] == 'M' && bytes[1] == 'Z' ? TP_GUEST_WINDOWS : TP_GUEST_NONE;
    if (!memcmp(bytes, "XBEH", 4))
        return TP_GUEST_XBOX;
    if (!memcmp(bytes, "XEX2", 4) || !memcmp(bytes, "CON ", 4) || !memcmp(bytes, "LIVE", 4) ||
        !memcmp(bytes, "PIRS", 4))
        return TP_GUEST_XBOX360;
    if (bytes[0] == 'M' && bytes[1] == 'Z')
        return TP_GUEST_WINDOWS;
    return TP_GUEST_NONE;
}

static int same_name(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return 0;
    return *a == *b;
}

static int has_suffix(const char *name, const char *suffix)
{
    size_t n = strlen(name), s = strlen(suffix);
    return n > s && same_name(name + n - s, suffix);
}

static tp_guest_kind kind_of_file(const char *path)
{
    unsigned char head[4];
    FILE *f = fopen(path, "rb");
    if (!f)
        return TP_GUEST_NONE;
    size_t n = fread(head, 1, sizeof(head), f);
    fclose(f);
    return tp_title_kind_of_bytes(head, (unsigned long)n);
}

/* Installers and helpers that lie beside a game and are never the game. */
static int is_helper(const char *name)
{
    static const char *const starts[] = {"unins", "setup", "vcredist", "vc_redist", "dxsetup", "crash"};
    for (size_t i = 0; i < sizeof(starts) / sizeof(starts[0]); i++) {
        size_t k = 0;
        while (starts[i][k] && tolower((unsigned char)name[k]) == starts[i][k])
            k++;
        if (!starts[i][k])
            return 1;
    }
    return 0;
}

/* A folder can hold several candidates. The more specific one wins, and among equals the first name in
 * order, so that the answer does not depend on the order in which the file system lists them. */
static int rank_of(const char *name, tp_guest_kind kind)
{
    if (kind == TP_GUEST_XBOX360 && same_name(name, "default.xex"))
        return 40;
    if (kind == TP_GUEST_XBOX && same_name(name, "default.xbe"))
        return 40;
    if (kind == TP_GUEST_XBOX360 || kind == TP_GUEST_XBOX)
        return 30;
    if (kind == TP_GUEST_WINDOWS && has_suffix(name, ".exe"))
        return is_helper(name) ? 0 : 10;
    return 0;
}

tp_status tp_title_detect(const char *path, tp_title *out)
{
    if (!path || !*path || !out)
        return TP_ERR_INVALID;
    memset(out, 0, sizeof(*out));

    struct stat st;
    if (stat(path, &st) != 0)
        return TP_ERR_NOT_FOUND;
    if (!S_ISDIR(st.st_mode)) {
        out->kind = kind_of_file(path);
        return out->kind == TP_GUEST_NONE ? TP_ERR_NOT_FOUND : TP_OK;
    }

    DIR *dir = opendir(path);
    if (!dir)
        return TP_ERR_IO;
    int best = 0;
    struct dirent *item;
    while ((item = readdir(dir))) {
        const char *name = item->d_name;
        if (same_name(name, "MicrosoftGame.config")) {
            /* The config names the executable; the guest reads it. */
            out->kind = TP_GUEST_XBOX_SERIES;
            out->entry[0] = '\0';
            best = 100;
            break;
        }
        if (name[0] == '.' || strlen(name) >= sizeof(out->entry))
            continue;
        char full[1024];
        int n = snprintf(full, sizeof(full), "%s/%s", path, name);
        if (n < 0 || (size_t)n >= sizeof(full) || stat(full, &st) != 0 || !S_ISREG(st.st_mode))
            continue;
        tp_guest_kind kind = kind_of_file(full);
        int rank = rank_of(name, kind);
        if (rank > best || (rank && rank == best && strcmp(name, out->entry) < 0)) {
            best = rank;
            out->kind = kind;
            memcpy(out->entry, name, strlen(name) + 1);
        }
    }
    closedir(dir);
    return best ? TP_OK : TP_ERR_NOT_FOUND;
}
