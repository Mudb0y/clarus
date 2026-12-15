/*
 * clarus_posix_compat.h -- the few POSIX functions the command-line programs and the interface
 * tests use that the mingw-w64 C library does not have, written over the standard ones. Put in front
 * of the programs of cli/ and the tests of tests/api in a Windows build (mk/target-mingw-common.mk,
 * -include); nothing in the library uses it.
 */
#ifndef CLARUS_POSIX_COMPAT_H
#define CLARUS_POSIX_COMPAT_H

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>

/* getline: reads one line, newline included, into a buffer that grows as needed. */
static inline ssize_t getline(char **line, size_t *cap, FILE *f)
{
    size_t n = 0;
    int c;

    if (line == NULL || cap == NULL || f == NULL)
        return -1;
    if (*line == NULL || *cap < 2) {
        char *p = realloc(*line, 128);
        if (p == NULL)
            return -1;
        *line = p;
        *cap = 128;
    }
    while ((c = fgetc(f)) != EOF) {
        if (n + 2 > *cap) {
            char *p = realloc(*line, *cap * 2);
            if (p == NULL)
                return -1;
            *line = p;
            *cap *= 2;
        }
        (*line)[n++] = (char)c;
        if (c == '\n')
            break;
    }
    if (n == 0)
        return -1;
    (*line)[n] = '\0';
    return (ssize_t)n;
}

#endif
