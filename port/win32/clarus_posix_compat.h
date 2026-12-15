/*
 * clarus_posix_compat.h -- the few POSIX functions the command-line programs, the developer tools
 * and the interface tests use that the mingw-w64 C library does not have, written over the standard
 * ones. Put in front of the programs of cli/, the developer tools of tools/dev/ with src/levels, and
 * the tests of tests/api in a Windows build (build.zig, -include);
 * nothing in the library uses it.
 */
#ifndef CLARUS_POSIX_COMPAT_H
#define CLARUS_POSIX_COMPAT_H

#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

/* What a thread of fmemopen's writes into the pipe it reads from. */
struct clarus_fmem_feed {
    int fd;
    const char *bytes;
    size_t left;
};

static inline void __cdecl clarus_fmem_feed_run(void *arg)
{
    struct clarus_fmem_feed *feed = arg;

    /* Ends early, with the write failing, if the stream is closed before it is read through. */
    while (feed->left > 0) {
        unsigned chunk = feed->left < (1u << 20) ? (unsigned)feed->left : (1u << 20);
        int n = _write(feed->fd, feed->bytes, chunk);
        if (n <= 0)
            break;
        feed->bytes += n;
        feed->left -= (size_t)n;
    }
    _close(feed->fd);
    free(feed);
}

/*
 * fmemopen, for reading (modes "r" and "rb"): a stream of the `size` bytes at `buf`, which must
 * outlive it. The C library has no stream over memory, so the bytes go through an anonymous pipe,
 * written by a thread of their own so that a pipe's buffer is no limit on the size; nothing is
 * written to a disk. As POSIX has it, the bytes are read as they are, with no newline translation.
 * The modes that write are not provided (errno EINVAL).
 */
static inline FILE *fmemopen(void *buf, size_t size, const char *mode)
{
    struct clarus_fmem_feed *feed;
    int fds[2];
    FILE *f;

    if (mode == NULL || mode[0] != 'r' || strchr(mode, '+') != NULL || (buf == NULL && size > 0)) {
        errno = EINVAL;
        return NULL;
    }
    if (_pipe(fds, 1u << 16, _O_BINARY | _O_NOINHERIT) != 0)
        return NULL;
    feed = malloc(sizeof *feed);
    if (feed == NULL) {
        _close(fds[0]);
        _close(fds[1]);
        errno = ENOMEM;
        return NULL;
    }
    feed->fd = fds[1];
    feed->bytes = buf;
    feed->left = size;
    /* _beginthread's thread closes its own handle when it ends. */
    if (_beginthread(clarus_fmem_feed_run, 0, feed) == (uintptr_t)-1) {
        _close(fds[0]);
        _close(fds[1]);
        free(feed);
        return NULL;
    }
    f = _fdopen(fds[0], "rb");
    if (f == NULL)
        _close(fds[0]); /* the thread's write fails, and it ends */
    return f;
}

#endif
