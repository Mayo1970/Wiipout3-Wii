#ifndef WIPE_FILE_REPLACE_H
#define WIPE_FILE_REPLACE_H

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#ifdef _WIN32
/* Avoid windows.h here: BIOS code defines its own RECT and event API. */
__declspec(dllimport) int __stdcall MoveFileExA(const char *, const char *, unsigned long);
#endif

#ifdef __wii__
enum { SHIP_BACKUP_PATH = 1600 };

/* Takes back the old file when power was lost inside ship_file_replace. */
static inline void ship_file_recover(const char *path)
{
    char backup[SHIP_BACKUP_PATH];
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    else if (snprintf(backup, sizeof backup, "%s.bak", path) < (int)sizeof backup) rename(backup, path);
}

/* libfat's rename cannot replace a file, so the old one waits under another name until the new one is in place. */
static inline bool ship_fat_replace(const char *tmp, const char *path)
{
    char backup[SHIP_BACKUP_PATH];
    if (snprintf(backup, sizeof backup, "%s.bak", path) >= (int)sizeof backup) return false;
    if (remove(backup) && errno != ENOENT) return false;
    const bool old = rename(path, backup) == 0;
    if (!old && errno != ENOENT) return false;
    if (rename(tmp, path)) {
        if (old) rename(backup, path);
        return false;
    }
    if (old) remove(backup);
    return true;
}
#endif

/* Both names are on the same filesystem: never unlink the old save first,
 * except on the Switch, where rename cannot replace a file. */
static inline bool ship_file_replace(const char *tmp, const char *path)
{
#ifdef _WIN32
    return MoveFileExA(tmp, path, 0x1u /* MOVEFILE_REPLACE_EXISTING */) != 0;
#elif defined(__SWITCH__)
    return (remove(path) == 0 || errno == ENOENT) && rename(tmp, path) == 0;
#elif defined(__wii__)
    return ship_fat_replace(tmp, path);
#else
    return rename(tmp, path) == 0;
#endif
}

#endif
