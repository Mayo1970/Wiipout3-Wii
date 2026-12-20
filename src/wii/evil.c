/* Read-only device for the .evil file. All numbers in the file are big-endian, as on the Wii.
 * tools/data_converter/worker.js writes the same layout. */
#include "evil.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/iosupport.h>
#include <sys/stat.h>
#include <unistd.h>

enum { EVIL_VERSION = 1, MAX_ENTRIES = 4096, PATH_BYTES = 200 };

typedef struct {
    char magic[4];
    uint32_t version, count, file_bytes;
} EvilHeader;

typedef struct {
    uint32_t offset, size;
    char path[PATH_BYTES]; /* NUL-terminated, relative to the assets folder */
} EvilEntry;

_Static_assert(sizeof(EvilHeader) == 16 && sizeof(EvilEntry) == 208, "the .evil layout is fixed");

/* Each open file has its own descriptor, so the music thread and the game never share a position. */
typedef struct {
    int fd;
    const EvilEntry *entry;
    off_t position;
    bool placed; /* the descriptor is at position */
} EvilFile;

typedef struct {
    char prefix[PATH_BYTES + 1];
    size_t prefix_length;
    uint32_t next;
} EvilDir;

static char container[64];
static struct stat container_stat;
static EvilEntry *entries;
static uint32_t entry_count;

/* Drops the device name and the outer slashes; the root is "". */
static bool inner_path(const char *path, char *out, size_t n)
{
    const char *colon = strchr(path, ':');
    if (colon) path = colon + 1;
    while (*path == '/') path++;
    size_t length = strlen(path);
    while (length && path[length - 1] == '/') length--;
    if (length >= n) return false;
    memcpy(out, path, length);
    out[length] = '\0';
    return true;
}

/* FAT ignores case, so the .evil file does too. */
static const EvilEntry *find_entry(const char *path)
{
    for (uint32_t i = 0; i < entry_count; i++)
        if (!strcasecmp(entries[i].path, path)) return &entries[i];
    return NULL;
}

static bool is_folder(const char *path)
{
    const size_t length = strlen(path);
    if (!length) return true;
    for (uint32_t i = 0; i < entry_count; i++)
        if (!strncasecmp(entries[i].path, path, length) && entries[i].path[length] == '/') return true;
    return false;
}

static void fill_stat(struct stat *st, const EvilEntry *entry)
{
    *st = (struct stat){0};
    st->st_nlink = 1;
    st->st_mode = entry ? S_IFREG | 0444 : S_IFDIR | 0555;
    st->st_size = entry ? entry->size : 0;
    st->st_blksize = container_stat.st_blksize;
    st->st_mtime = container_stat.st_mtime;
}

static int evil_open(struct _reent *r, void *state, const char *path, int flags, int mode)
{
    (void)mode;
    EvilFile *file = state;
    char inner[PATH_BYTES];
    if ((flags & O_ACCMODE) != O_RDONLY) {
        r->_errno = EROFS;
        return -1;
    }
    const EvilEntry *entry = inner_path(path, inner, sizeof inner) ? find_entry(inner) : NULL;
    if (!entry) {
        r->_errno = ENOENT;
        return -1;
    }
    const int fd = open(container, O_RDONLY);
    if (fd < 0) return -1;
    *file = (EvilFile){.fd = fd, .entry = entry};
    return 0;
}

static int evil_close(struct _reent *r, void *state)
{
    (void)r;
    return close(((EvilFile *)state)->fd);
}

static ssize_t evil_read(struct _reent *r, void *state, char *out, size_t bytes)
{
    (void)r;
    EvilFile *file = state;
    const off_t size = file->entry->size;
    if (file->position >= size) return 0;
    if ((off_t)bytes > size - file->position) bytes = (size_t)(size - file->position);
    if (!file->placed) {
        if (lseek(file->fd, file->entry->offset + file->position, SEEK_SET) < 0) return -1;
        file->placed = true;
    }
    const ssize_t got = read(file->fd, out, bytes);
    if (got < 0) file->placed = false;
    else file->position += got;
    return got;
}

/* Only a read moves the descriptor: a seek in a file this large can cost SD card reads. */
static off_t evil_seek(struct _reent *r, void *state, off_t offset, int whence)
{
    EvilFile *file = state;
    const off_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? file->position : file->entry->size;
    const off_t target = base + offset;
    if (target < 0) {
        r->_errno = EINVAL;
        return -1;
    }
    if (target != file->position) file->placed = false;
    file->position = target;
    return target;
}

static int evil_fstat(struct _reent *r, void *state, struct stat *st)
{
    (void)r;
    fill_stat(st, ((EvilFile *)state)->entry);
    return 0;
}

static int evil_stat(struct _reent *r, const char *path, struct stat *st)
{
    char inner[PATH_BYTES];
    const bool fits = inner_path(path, inner, sizeof inner);
    const EvilEntry *entry = fits ? find_entry(inner) : NULL;
    if (!entry && (!fits || !is_folder(inner))) {
        r->_errno = ENOENT;
        return -1;
    }
    fill_stat(st, entry);
    return 0;
}

static DIR_ITER *evil_diropen(struct _reent *r, DIR_ITER *iterator, const char *path)
{
    EvilDir *dir = iterator->dirStruct;
    if (!inner_path(path, dir->prefix, PATH_BYTES) || !is_folder(dir->prefix)) {
        r->_errno = ENOENT;
        return NULL;
    }
    if (*dir->prefix) strcat(dir->prefix, "/");
    dir->prefix_length = strlen(dir->prefix);
    dir->next = 0;
    return iterator;
}

static int evil_dirreset(struct _reent *r, DIR_ITER *iterator)
{
    (void)r;
    ((EvilDir *)iterator->dirStruct)->next = 0;
    return 0;
}

/* A folder has no entry of its own, so the first file below it stands for it. */
static int evil_dirnext(struct _reent *r, DIR_ITER *iterator, char *name, struct stat *st)
{
    EvilDir *dir = iterator->dirStruct;
    while (dir->next < entry_count) {
        const uint32_t at = dir->next++;
        const char *path = entries[at].path;
        if (strncasecmp(path, dir->prefix, dir->prefix_length)) continue;
        const char *child = path + dir->prefix_length;
        const size_t length = strcspn(child, "/");
        const bool folder = child[length] == '/';
        bool seen = false;
        for (uint32_t i = 0; folder && !seen && i < at; i++)
            seen = !strncasecmp(entries[i].path, path, dir->prefix_length + length + 1);
        if (seen) continue;
        memcpy(name, child, length);
        name[length] = '\0';
        if (st) fill_stat(st, folder ? NULL : &entries[at]);
        return 0;
    }
    r->_errno = ENOENT;
    return -1;
}

static int evil_dirclose(struct _reent *r, DIR_ITER *iterator)
{
    (void)r;
    (void)iterator;
    return 0;
}

static const devoptab_t device = {
    .name = "evil",
    .structSize = sizeof(EvilFile),
    .open_r = evil_open,
    .close_r = evil_close,
    .read_r = evil_read,
    .seek_r = evil_seek,
    .fstat_r = evil_fstat,
    .stat_r = evil_stat,
    .dirStateSize = sizeof(EvilDir),
    .diropen_r = evil_diropen,
    .dirreset_r = evil_dirreset,
    .dirnext_r = evil_dirnext,
    .dirclose_r = evil_dirclose,
};

static bool entry_is_valid(const EvilEntry *entry, uint32_t data_start, uint32_t file_bytes)
{
    return entry->path[0] && memchr(entry->path, '\0', sizeof entry->path) && entry->offset >= data_start &&
           entry->offset <= file_bytes && entry->size <= file_bytes - entry->offset;
}

/* The exact size in the header finds a copy that stopped before its end. */
static bool read_index(FILE *f)
{
    EvilHeader header;
    if (fread(&header, sizeof header, 1, f) != 1 || memcmp(header.magic, "EVIL", 4) ||
        header.version != EVIL_VERSION || !header.count || header.count > MAX_ENTRIES ||
        (off_t)header.file_bytes != container_stat.st_size) return false;
    entries = malloc(header.count * sizeof *entries);
    if (!entries || fread(entries, sizeof *entries, header.count, f) != header.count) return false;
    const uint32_t data_start = (uint32_t)(sizeof header + header.count * sizeof *entries);
    for (uint32_t i = 0; i < header.count; i++)
        if (!entry_is_valid(&entries[i], data_start, header.file_bytes)) return false;
    entry_count = header.count;
    return find_entry("manifest.txt") != NULL;
}

EvilStatus evil_mount(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return EVIL_MISSING;
    const bool ok = (size_t)snprintf(container, sizeof container, "%s", path) < sizeof container &&
                    !stat(path, &container_stat) && read_index(f);
    fclose(f);
    if (ok && AddDevice(&device) >= 0) return EVIL_MOUNTED;
    free(entries);
    entries = NULL;
    entry_count = 0;
    return EVIL_DAMAGED;
}
