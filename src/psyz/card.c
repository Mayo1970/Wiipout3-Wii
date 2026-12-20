#define _POSIX_C_SOURCE 200809L
#include "card.h"
#include <romio.h>
#include <dirent.h>
#include "wipe/file_replace.h"
#include "wipe/temp_file.h"
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "wipe/card_image.h"
#include <kernel.h>
#include <libapi.h>
#ifdef __wii__
/* The card stays in memory and a worker writes it, so that no field waits for the SD card. */
#include "../wii/file_writer.h"
#define mc_read file_writer_card_read
#define mc_save file_writer_card_save
#endif
#undef close /* host descriptor returned by mkstemp, not a BIOS card handle */

enum { CARD_NAME = 20, CARD_BLOCK = 8192, CARD_FILES = 16 };

static struct {
    char *directory[2];
    bool raw[2];
    struct {
        FILE *file;
        bool async;
        char raw_name[5 + CARD_NAME + 1];
    } files[CARD_FILES];
    struct {
        char name[CARD_NAME + 1];
        long size;
    } *found;
    unsigned found_count, found_next;
} card;

bool ship_psyz_card_insert(unsigned port, const char *directory)
{
    if (port > 1) return false;
    char *copy = NULL;
    struct stat status;
    if (directory && stat(directory, &status)) return false;
    if (directory) {
        if (!(copy = malloc(strlen(directory) + 1))) return false;
        strcpy(copy, directory);
    }
    free(card.directory[port]);
    card.directory[port] = copy;
    card.raw[port] = directory && !S_ISDIR(status.st_mode);
    return true;
}

bool ship_psyz_card_present(unsigned port)
{
    return port < 2 && card.directory[port] != NULL;
}

/* A request completes, or times out on an empty slot or a multitap card. */
static bool card_request(long chan)
{
    bool present = (chan & 15) == 0 && card.directory[(chan >> 4) & 1];
    unsigned spec = present ? EvSpIOE : EvSpTIMOUT;
    DeliverEvent(SwCARD, spec);
    DeliverEvent(HwCARD, spec);
    return present;
}

void InitCARD2(long val) { (void)val; }
long StartCARD2(void) { return 1; }
void _bu_init(void) {}
void _new_card(void) {}
long _card_info(long chan) { card_request(chan); return 1; }
long _card_load(long chan) { card_request(chan); return 1; }
long _card_read(long chan, long block, unsigned char *buf)
{
    (void)block; (void)buf;
    return card_request(chan);
}
long _card_write(long chan, long block, unsigned char *buf)
{
    (void)block; (void)buf;
    return card_request(chan);
}
long _card_clear(long chan) { return _card_write(chan, 0x3f, NULL); }

/* "buP0:" names port P's card; the rest is its file name. */
static const char *card_directory(const char *name, const char **rest)
{
    if (strncmp(name, "bu", 2) || (name[2] != '0' && name[2] != '1') || name[3] != '0' || name[4] != ':')
        return NULL;
    *rest = name + 5;
    return card.directory[name[2] - '0'];
}

static char *card_path(const char *name)
{
    const char *file;
    const char *directory = card_directory(name, &file);
    if (!directory) return NULL;
    size_t length = strlen(file);
    if (!length || length > CARD_NAME || strchr(file, '/') || strchr(file, '\\')) return NULL;
    char *path = malloc(strlen(directory) + length + 2);
    if (path) sprintf(path, "%s/%s", directory, file);
    return path;
}

static const char *raw_path(const char *name, const char **file)
{
    const char *path = card_directory(name, file);
    return path && card.raw[name[2] - '0'] ? path : NULL;
}

static uint8_t *raw_load(const char *path)
{
    uint8_t *data = malloc(MC_SIZE);
    if (!data || mc_read(path, data)) return data;
    free(data);
    return NULL;
}

static bool raw_put(const char *path, const char *file, const void *data, size_t size)
{
    uint8_t *image = raw_load(path);
    bool ok = image && mc_put(image, file, data, size) && mc_save(path, image);
    free(image);
    return ok;
}

bool ship_psyz_card_replace_named(const char *name, const char *previous, const void *data, size_t size)
{
    const char *file;
    const char *image = raw_path(name, &file);
    if (previous && !strcmp(previous, name)) previous = NULL;
    if (previous && strncmp(previous, name, 5)) return false;
    if (image) {
        if (!previous) return raw_put(image, file, data, size);
        uint8_t *contents = raw_load(image);
        const bool ok = contents && mc_remove(contents, previous + 5) &&
            mc_put(contents, file, data, size) && mc_save(image, contents);
        free(contents);
        return ok;
    }
    char *path = card_path(name);
    if (!path) return false;
    const size_t n = strlen(path);
    char *tmp = malloc(n + sizeof ".XXXXXX");
    bool ok = false;
    if (tmp) {
        memcpy(tmp, path, n);
        memcpy(tmp + n, ".XXXXXX", sizeof ".XXXXXX");
        int fd = mkstemp(tmp);
        if (fd >= 0) {
            FILE *f = fdopen(fd, "wb");
            if (f) {
                ok = fwrite(data, 1, size, f) == size;
                if (fclose(f) != 0) ok = false;
            } else {
                close(fd);
            }
            ok = ok && ship_file_replace(tmp, path);
            if (!ok) unlink(tmp);
        }
        free(tmp);
    }
    free(path);
    if (ok && previous) ok = erase((char *)previous) != 0;
    return ok;
}

bool ship_psyz_card_replace(const char *name, const void *data, size_t size)
{
    return ship_psyz_card_replace_named(name, NULL, data, size);
}

#ifdef _WIN32
int psyz_open(const char *name, int flags, ...)
#else
int psyz_open(const char *name, int flags)
#endif
{
    int fd = 0;
    while (fd < CARD_FILES && card.files[fd].file) ++fd;
    if (fd == CARD_FILES) return -1;
    const char *entry;
    const char *image = raw_path(name, &entry);
    if (image) {
        const size_t size = (size_t)((unsigned)flags >> 16) * CARD_BLOCK;
        if ((flags & FCREAT) && !raw_put(image, entry, NULL, size)) return -1;
        uint8_t *data = raw_load(image);
        CardImageFile saved;
        FILE *stream = data && mc_find(data, entry, &saved) ? ship_tmpfile() : NULL;
        if (stream) {
            bool ok = true;
            size_t left = saved.size;
            for (unsigned i = 0; i < saved.count; ++i) {
                const size_t bytes = left < MC_BLOCK ? left : MC_BLOCK;
                ok = ok && fwrite(data + saved.blocks[i] * MC_BLOCK, 1, bytes, stream) == bytes;
                left -= bytes;
            }
            if (!ok) { fclose(stream); stream = NULL; }
            else rewind(stream);
        }
        free(data);
        if (!stream) return -1;
        card.files[fd].file = stream;
        card.files[fd].async = (flags & FASYNC) != 0;
        if (flags & (FCREAT | FWRITE)) strcpy(card.files[fd].raw_name, name);
        return fd;
    }
    char *path = card_path(name);
    if (!path) return -1;
    FILE *file = NULL;
    if (flags & FCREAT) {
        file = fopen(path, "w+b");
        for (size_t i = 0, size = (size_t)((unsigned)flags >> 16) * CARD_BLOCK; file && i < size; ++i)
            if (fputc(0, file) == EOF) {
                fclose(file);
                file = NULL;
            }
        if (file) rewind(file);
    } else if (flags & (FREAD | FWRITE)) {
        file = fopen(path, flags & FWRITE ? "r+b" : "rb");
    }
    free(path);
    if (!file) return -1;
    card.files[fd].file = file;
    card.files[fd].async = (flags & FASYNC) != 0;
    return fd;
}

int psyz_close(int fd)
{
    if (fd < 0 || fd >= CARD_FILES || !card.files[fd].file) return -1;
    fclose(card.files[fd].file);
    card.files[fd].file = NULL;
    card.files[fd].raw_name[0] = 0;
    return fd;
}

static FILE *card_file(long fd)
{
    return fd >= 0 && fd < CARD_FILES ? card.files[fd].file : NULL;
}

#ifdef _WIN32
int psyz_read(int fd, void *buffer, unsigned length)
#else
long psyz_read(long fd, void *buffer, long length)
#endif
{
    FILE *file = card_file(fd);
    if (!file || (long)length < 0) return -1;
    long done = (long)fread(buffer, 1, (size_t)length, file);
    if (card.files[fd].async) DeliverEvent(SwCARD, EvSpIOE);
    return done;
}

#ifdef _WIN32
int psyz_write(int fd, const void *buffer, unsigned length)
#else
int psyz_write(int fd, char *buffer, int length)
#endif
{
    FILE *file = card_file(fd);
    if (!file || (int)length < 0) return -1;
    int done = (int)fwrite(buffer, 1, (size_t)length, file);
    if (fflush(file)) done = -1;
    if (done >= 0 && card.files[fd].raw_name[0]) {
        const char *name = card.files[fd].raw_name, *entry;
        const char *image = raw_path(name, &entry);
        const long position = ftell(file);
        bool ok = image && position >= 0 && !fseek(file, 0, SEEK_END);
        const long size = ok ? ftell(file) : -1;
        uint8_t *data = size > 0 && size < MC_SIZE ? malloc((size_t)size) : NULL;
        ok = data && !fseek(file, 0, SEEK_SET) && fread(data, 1, (size_t)size, file) == (size_t)size &&
            raw_put(image, entry, data, (size_t)size);
        free(data);
        if (position < 0 || fseek(file, position, SEEK_SET) || !ok) done = -1;
    }
    if (card.files[fd].async) DeliverEvent(SwCARD, EvSpIOE);
    return done;
}

static bool card_match(const char *pattern, const char *name)
{
    for (; *pattern; ++pattern, ++name) {
        if (*pattern == '*') return true;
        if (!*name || (*pattern != '?' && *pattern != *name)) return false;
    }
    return !*name;
}

static int card_order(const void *left, const void *right)
{
    return strcmp((const char *)left, (const char *)right);
}

/* Card files are the directory's regular files. */
static bool card_size(const char *directory, const char *name, long *size)
{
    char path[4096];
    struct stat status;
    if ((size_t)snprintf(path, sizeof path, "%s/%s", directory, name) >= sizeof path || stat(path, &status) ||
        !S_ISREG(status.st_mode))
        return false;
    *size = (long)status.st_size;
    return true;
}

/* The game reads names and byte sizes; attributes stay zero. */
static struct DIRENTRY *card_entry(struct DIRENTRY *entry)
{
    if (card.found_next >= card.found_count) return NULL;
    memset(entry, 0, sizeof *entry);
    size_t length = strlen(card.found[card.found_next].name);
    memcpy(entry->name, card.found[card.found_next].name, length);
    entry->size = (int)card.found[card.found_next++].size;
    return entry;
}

struct DIRENTRY *firstfile(char *pattern, struct DIRENTRY *entry)
{
    const char *match;
    const char *directory = card_directory(pattern, &match);
    card.found_count = card.found_next = 0;
    if (directory && card.raw[pattern[2] - '0']) {
        uint8_t *image = raw_load(directory);
        if (!image) return NULL;
        void *found = realloc(card.found, (MC_BLOCKS - 1) * sizeof *card.found);
        if (found) {
            card.found = found;
            for (unsigned i = 1; i < MC_BLOCKS; ++i) {
                CardImageFile file;
                if (!mc_file(image, i, &file) || !card_match(*match ? match : "*", file.name)) continue;
                strcpy(card.found[card.found_count].name, file.name);
                card.found[card.found_count++].size = file.size;
            }
            qsort(card.found, card.found_count, sizeof *card.found, card_order);
        }
        free(image);
        return card_entry(entry);
    }
    DIR *listing = directory ? opendir(directory) : NULL;
    if (!listing) return NULL;
    for (struct dirent *item; (item = readdir(listing));) {
        long size;
        if (strlen(item->d_name) > CARD_NAME || !card_match(*match ? match : "*", item->d_name) ||
            !card_size(directory, item->d_name, &size))
            continue;
        void *found = realloc(card.found, (card.found_count + 1) * sizeof *card.found);
        if (!found) break;
        card.found = found;
        strcpy(card.found[card.found_count].name, item->d_name);
        card.found[card.found_count++].size = size;
    }
    closedir(listing);
    qsort(card.found, card.found_count, sizeof *card.found, card_order);
    return card_entry(entry);
}

struct DIRENTRY *nextfile(struct DIRENTRY *entry)
{
    return card_entry(entry);
}

long erase(char *name)
{
    const char *entry;
    const char *path_image = raw_path(name, &entry);
    if (path_image) {
        uint8_t *image = raw_load(path_image);
        const bool ok = image && mc_remove(image, entry) && mc_save(path_image, image);
        free(image);
        return ok;
    }
    char *path = card_path(name);
    long removed = path && !remove(path);
    free(path);
    return removed;
}

/* Erases every file on the card; an empty slot does not format. */
long format(char *device)
{
    const char *rest;
    const char *path = raw_path(device, &rest);
    if (path) {
        uint8_t *image = malloc(MC_SIZE);
        if (!image) return 0;
        mc_format(image);
        const bool ok = mc_save(path, image);
        free(image);
        return ok;
    }
    if (!card_directory(device, &rest)) return 0;
    struct DIRENTRY entry;
    char name[5 + CARD_NAME + 1] = {0};
    memcpy(name, device, 5);
    name[5] = '*';
    for (struct DIRENTRY *found = firstfile(name, &entry); found; found = nextfile(&entry)) {
        memcpy(name + 5, entry.name, CARD_NAME);
        if (!erase(name)) return 0;
    }
    return 1;
}
