/* SPDX-License-Identifier: MIT */
#include "trinity/status.h"

const char *tp_status_name(tp_status status)
{
    switch (status) {
    case TP_OK: return "ok";
    case TP_ERR_INVALID: return "invalid";
    case TP_ERR_NO_MEMORY: return "no-memory";
    case TP_ERR_NO_TABLES: return "no-page-tables";
    case TP_ERR_FULL: return "table-full";
    case TP_ERR_BACKEND: return "backend";
    case TP_ERR_IO: return "io";
    case TP_ERR_NOT_FOUND: return "not-found";
    }
    return "?";
}
