/* Wii music until WP3-20: an empty playlist, and every decode and source call fails. */
#include "../game/music_decode.h"
#include "../game/music_playlist.h"
#include "../game/music_source.h"
#include "wipe/link.h"
#include <string.h>

bool ship_music_decode_supported(const char *name)
{
    (void)name;
    return false;
}

ShipMusicDecoder *ship_music_decode_open(const char *path, const char *name, ShipMusicTags *tags)
{
    (void)path;
    (void)name;
    (void)tags;
    return NULL;
}

size_t ship_music_decode_read(ShipMusicDecoder *decoder, int16_t *stereo, size_t frames)
{
    (void)decoder;
    (void)stereo;
    (void)frames;
    return 0;
}

void ship_music_decode_close(ShipMusicDecoder *decoder)
{
    (void)decoder;
}

void ship_music_playlist_open(ShipMusicPlaylist *playlist, const ShipDisc *disc, const char *assets,
                              const char *user_assets, bool verify_files)
{
    (void)assets;
    (void)user_assets;
    (void)verify_files;
    *playlist = (ShipMusicPlaylist){.disc = disc};
}

void ship_music_playlist_close(ShipMusicPlaylist *playlist)
{
    *playlist = (ShipMusicPlaylist){0};
}

unsigned ship_music_folder_step(const ShipMusicPlaylist *playlist, unsigned track, int direction)
{
    (void)playlist;
    (void)track;
    (void)direction;
    return 1;
}

const ShipMusicTags *ship_music_track_labels(ShipMusicTrack *track)
{
    if (!track->labeled) {
        memset(&track->tags, 0, sizeof track->tags);
        track->labeled = true;
    }
    return &track->tags;
}

ShipMusicDecoder *ship_music_track_open(ShipMusicTrack *track)
{
    track->unavailable = true;
    return NULL;
}

bool ship_music_visit_folder(const char *folder, ShipMusicFileVisitor visit, void *context)
{
    (void)folder;
    (void)visit;
    (void)context;
    return false;
}

bool ship_music_visit_cached(const char *assets, const char *folder, bool verify_files, ShipMusicFileVisitor visit,
                             void *context)
{
    (void)assets;
    (void)folder;
    (void)verify_files;
    (void)visit;
    (void)context;
    return false;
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
