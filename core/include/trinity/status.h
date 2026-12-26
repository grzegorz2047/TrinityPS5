/* SPDX-License-Identifier: MIT */
#ifndef TRINITY_STATUS_H
#define TRINITY_STATUS_H

/* Every function that can fail returns one of these. Nothing in core aborts or exits. */
typedef enum tp_status {
    TP_OK = 0,
    TP_ERR_INVALID,   /* bad argument or a handle that is not live */
    TP_ERR_NO_MEMORY, /* the budget or the console has no memory left for this request */
    TP_ERR_NO_TABLES, /* bytes are left, but no page tables to map them */
    TP_ERR_FULL,      /* a table of fixed size inside core is full */
    TP_ERR_BACKEND,   /* the platform refused for another reason */
    TP_ERR_IO,
    TP_ERR_NOT_FOUND
} tp_status;

const char *tp_status_name(tp_status status);

#endif
