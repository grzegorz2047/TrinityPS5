/* SPDX-License-Identifier: MIT */
#ifndef TRINITY_CHECK_H
#define TRINITY_CHECK_H
#include <stdio.h>
#include <stdlib.h>

static int checks;
#define CHECK(what)                                                                     \
    do {                                                                                \
        checks++;                                                                       \
        if (!(what)) {                                                                  \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #what);          \
            exit(1);                                                                    \
        }                                                                               \
    } while (0)
#define RUN(test)                      \
    do {                               \
        test();                        \
        printf("ok %s\n", #test);      \
    } while (0)
#define DONE() (printf("%d checks\n", checks), 0)
#endif
