#ifndef WIPE_TEMP_FILE_H
#define WIPE_TEMP_FILE_H

#include <stdio.h>

/* tmpfile(), except on the Switch: it has no temporary directory, and
 * Horizon cannot delete an open file, so there the stream lives in memory. */
/* The Wii has no temporary directory either. */
#if defined(__SWITCH__) || defined(__wii__)
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

/* newlib's BSD funopen, which strict POSIX feature macros hide. */
FILE *funopen(const void *cookie, int (*read)(void *, char *, _READ_WRITE_BUFSIZE_TYPE),
              int (*write)(void *, const char *, _READ_WRITE_BUFSIZE_TYPE),
              fpos_t (*seek)(void *, fpos_t, int), int (*close)(void *));

typedef struct { char *bytes; size_t size, capacity, at; } ShipMemoryFile;

static int ship_memory_read(void *cookie, char *buf, _READ_WRITE_BUFSIZE_TYPE n)
{
    ShipMemoryFile *m = cookie;
    size_t left = m->at < m->size ? m->size - m->at : 0;
    if (n > left) n = left;
    memcpy(buf, m->bytes + m->at, n);
    m->at += n;
    return (int)n;
}

static int ship_memory_write(void *cookie, const char *buf, _READ_WRITE_BUFSIZE_TYPE n)
{
    ShipMemoryFile *m = cookie;
    if (n > INT_MAX || n > SIZE_MAX - m->at) { errno = EFBIG; return -1; }
    size_t end = m->at + n;
    if (end > m->capacity) {
        size_t capacity = m->capacity > 4096 ? m->capacity : 4096;
        while (capacity < end) capacity = capacity > SIZE_MAX / 2 ? end : capacity * 2;
        char *bytes = realloc(m->bytes, capacity);
        if (!bytes) { errno = ENOMEM; return -1; }
        m->bytes = bytes;
        m->capacity = capacity;
    }
    if (m->at > m->size) memset(m->bytes + m->size, 0, m->at - m->size);
    memcpy(m->bytes + m->at, buf, n);
    m->at = end;
    if (end > m->size) m->size = end;
    return (int)n;
}

static fpos_t ship_memory_seek(void *cookie, fpos_t offset, int whence)
{
    ShipMemoryFile *m = cookie;
    fpos_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? (fpos_t)m->at : (fpos_t)m->size;
    if (offset < -base) { errno = EINVAL; return -1; }
    m->at = (size_t)(base + offset);
    return (fpos_t)m->at;
}

static int ship_memory_close(void *cookie)
{
    ShipMemoryFile *m = cookie;
    free(m->bytes);
    free(m);
    return 0;
}

static inline FILE *ship_tmpfile(void)
{
    ShipMemoryFile *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    FILE *f = funopen(m, ship_memory_read, ship_memory_write, ship_memory_seek, ship_memory_close);
    if (!f) free(m);
    return f;
}
#else
#define ship_tmpfile tmpfile
#endif

#endif
