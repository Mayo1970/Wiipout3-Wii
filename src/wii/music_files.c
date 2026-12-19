/* The Wii's music folders: walked on the SD card with no cache and no writes.
 * Sources, copies and removal are not offered here, so they stay stubs. */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../game/music_decode.h"
#include "../game/music_source.h"
#include "wipe/link.h"

typedef struct {
    ShipMusicFileVisitor visit;
    void *context;
} Walk;

/* Depth first; a name starting with '.' is skipped and an unreadable folder is passed over. */
static bool walk(const Walk *state, const char *folder, const char *relative)
{
    DIR *dir = opendir(folder);
    if (!dir) return true;
    bool ok = true;
    struct dirent *entry;
    while (ok && (entry = readdir(dir))) {
        if (entry->d_name[0] == '.') continue;
        const size_t path_bytes = strlen(folder) + strlen(entry->d_name) + 2;
        const size_t relative_bytes = strlen(relative) + strlen(entry->d_name) + 2;
        char *path = malloc(path_bytes), *name = malloc(relative_bytes);
        struct stat info;
        if (!path || !name) {
            ok = false;
        } else {
            snprintf(path, path_bytes, "%s/%s", folder, entry->d_name);
            snprintf(name, relative_bytes, "%s/%s", relative, entry->d_name);
            if (stat(path, &info) == 0) {
                if (S_ISDIR(info.st_mode)) ok = walk(state, path, name);
                else if (S_ISREG(info.st_mode) && ship_music_decode_supported(entry->d_name))
                    ok = state->visit(state->context, path, name);
            }
        }
        free(path);
        free(name);
    }
    closedir(dir);
    return ok;
}

bool ship_music_visit_folder(const char *folder, ShipMusicFileVisitor visit, void *context)
{
    size_t length = strlen(folder);
    while (length > 1 && folder[length - 1] == '/') length--;
    char *root = malloc(length + 1);
    if (!root) return false;
    memcpy(root, folder, length);
    root[length] = '\0';
    const char *base = strrchr(root, '/');
    base = base ? base + 1 : root;
    if (!*base) base = "Music";
    DIR *probe = opendir(root);
    if (!probe) {
        free(root);
        return false;
    }
    closedir(probe);
    const Walk walk_state = {visit, context};
    const bool ok = walk(&walk_state, root, base);
    free(root);
    return ok;
}

bool ship_music_visit_cached(const char *assets, const char *folder, bool verify_files, ShipMusicFileVisitor visit,
                             void *context)
{
    (void)assets;
    (void)verify_files;
    return ship_music_visit_folder(folder, visit, context);
}

void ship_music_sources_visit(const char *assets, ShipMusicFolderVisitor visit, void *context)
{
    (void)assets;
    (void)visit;
    (void)context;
}

bool ship_music_copy_preferred(const char *assets)
{
    (void)assets;
    return false;
}

int ship_music_source_add(const char *assets, const char *folder, bool copy)
{
    (void)assets;
    (void)folder;
    (void)copy;
    return LINK_MUSIC_ERROR;
}

int ship_music_source_unpack(const char *assets, const char *archive, ShipMusicUnpack unpack)
{
    (void)assets;
    (void)archive;
    (void)unpack;
    return LINK_MUSIC_ERROR;
}

bool ship_music_entries(const char *assets, ShipMusicEntries *list)
{
    (void)assets;
    *list = (ShipMusicEntries){0};
    return false;
}

void ship_music_entries_free(ShipMusicEntries *list)
{
    *list = (ShipMusicEntries){0};
}

bool ship_music_remove(const char *assets, const char *source, const char *path)
{
    (void)assets;
    (void)source;
    (void)path;
    return false;
}
