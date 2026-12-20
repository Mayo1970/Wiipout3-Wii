/* The Wii's music decoder: FLAC only. A worker thread decodes into a ring that
 * the game thread reads, so a read never waits for the SD card. */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef __wii__
#include <gccore.h>
#else
#include <pthread.h>
#endif

#include "../game/music_decode.h"
#include "music_stream.h"
#include "profile.h"

/* As src/dr_flac_impl.c, so both see one drflac struct. */
#define DR_FLAC_BUFFER_SIZE 65536
#include "dr_flac.h"

enum {
    RING_FRAMES = 131072,
    BLOCK = 1024,
    HALF_SECOND = 22050,
    RATE = 44100,
    FULL_PAUSE_US = 10000,
    PACE_PAUSE_US = 8000,
    FILL_PAUSE_US = 4000, /* still 5 times the playing speed, but with no block of work that costs a picture */
#ifdef __wii__
    WORKER_STACK = 128 << 10, /* dr_flac's open keeps a 66 KB struct on the stack */
    WORKER_PRIORITY = 72, /* above G's 64, so G cannot starve the decoder */
#endif
};

struct ShipMusicDecoder {
    char *path;
    bool started;
};

static int16_t music_ring[RING_FRAMES * 2] __attribute__((aligned(32)));
static int16_t decode_buf[BLOCK * 2];
static SDL_Mutex *lock;
static SDL_Condition *wake;
static bool worker_started;
static uint32_t generation; /* bumped by close; a track's worker stops when it no longer matches */
static uint32_t write_pos, read_pos; /* free-running frame counters */
static bool has_data, finished, failed;
static uint32_t starved;
static bool request_pending;
static uint32_t request_generation;
static char *request_path;

#ifdef __wii__
static lwp_t worker;
static uint8_t worker_stack[WORKER_STACK] __attribute__((aligned(32)));
#else
static pthread_t worker;
#endif

static void copy_in(uint32_t at, const int16_t *pcm, uint32_t frames)
{
    const uint32_t offset = at & (RING_FRAMES - 1);
    const uint32_t first = frames < RING_FRAMES - offset ? frames : RING_FRAMES - offset;
    memcpy(&music_ring[offset * 2], pcm, first * 4);
    memcpy(music_ring, pcm + first * 2, (frames - first) * 4);
}

static void copy_out(int16_t *out, uint32_t at, uint32_t frames)
{
    const uint32_t offset = at & (RING_FRAMES - 1);
    const uint32_t first = frames < RING_FRAMES - offset ? frames : RING_FRAMES - offset;
    memcpy(out, &music_ring[offset * 2], first * 4);
    memcpy(out + first * 2, music_ring, (frames - first) * 4);
}

static void wait_for_close(uint32_t gen)
{
    SDL_LockMutex(lock);
    while (gen == generation) SDL_WaitCondition(wake, lock);
    SDL_UnlockMutex(lock);
}

static void decode_track(drflac *flac, uint32_t gen)
{
    for (;;) {
        SDL_LockMutex(lock);
        const bool current = gen == generation;
        const bool room = RING_FRAMES - (write_pos - read_pos) >= BLOCK;
        SDL_UnlockMutex(lock);
        if (!current) return;
        if (!room) {
            usleep(FULL_PAUSE_US);
            continue;
        }
        profile_worker_begin();
        const drflac_uint64 got = drflac_read_pcm_frames_s16(flac, BLOCK, decode_buf);
        profile_worker_end();

        SDL_LockMutex(lock);
        if (gen != generation) {
            SDL_UnlockMutex(lock);
            return;
        }
        profile_worker_begin();
        copy_in(write_pos, decode_buf, (uint32_t)got);
        profile_worker_end();
        write_pos += (uint32_t)got;
        has_data = true;
        if (!got) finished = true;
        const uint32_t queued = write_pos - read_pos;
        SDL_UnlockMutex(lock);

        if (!got) {
            wait_for_close(gen);
            return;
        }
        /* Keep G's CPU share, most of all when the ring is well ahead of the reader. */
        usleep(queued > HALF_SECOND ? PACE_PAUSE_US : FILL_PAUSE_US);
    }
}

static void play(uint32_t gen, char *path)
{
    profile_worker_begin();
    drflac *flac = drflac_open_file(path, NULL);
    profile_worker_end();
    free(path);
    const bool ok = flac && flac->sampleRate == RATE && flac->channels == 2 && flac->bitsPerSample == 16;

    SDL_LockMutex(lock);
    const bool current = gen == generation;
    if (current) {
        read_pos = write_pos;
        has_data = finished = false;
        failed = !ok;
    }
    SDL_UnlockMutex(lock);
    if (current && ok) decode_track(flac, gen);
    if (flac) drflac_close(flac);
}

static void *worker_main(void *arg)
{
    (void)arg;
    profile_background_thread();
    for (;;) {
        SDL_LockMutex(lock);
        while (!request_pending) SDL_WaitCondition(wake, lock);
        const uint32_t gen = request_generation;
        char *path = request_path;
        request_pending = false;
        request_path = NULL;
        SDL_UnlockMutex(lock);
        play(gen, path);
    }
    return NULL;
}

static bool start_worker(void)
{
#ifdef __wii__
    return LWP_CreateThread(&worker, worker_main, NULL, worker_stack, sizeof worker_stack, WORKER_PRIORITY) == 0;
#else
    return pthread_create(&worker, NULL, worker_main, NULL) == 0;
#endif
}

static bool ensure_started(void)
{
    if (worker_started) return true;
    if (!lock) lock = SDL_CreateMutex();
    if (!wake) wake = SDL_CreateCondition();
    worker_started = lock && wake && start_worker();
    return worker_started;
}

/* Only the stem is used: "NN Artist - Title" gives the artist and title. */
static void tags_from_name(const char *name, ShipMusicTags *tags)
{
    char stem[256];
    const char *base = strrchr(name, '/');
    snprintf(stem, sizeof stem, "%s", base ? base + 1 : name);
    char *dot = strrchr(stem, '.');
    if (dot) *dot = '\0';
    const char *title = stem;
    while ((*title >= '0' && *title <= '9') || *title == ' ') title++;
    const char *separator = strstr(title, " - ");
    tags->artist[0] = '\0';
    if (separator) {
        snprintf(tags->artist, sizeof tags->artist, "%.*s", (int)(separator - title), title);
        title = separator + 3;
    }
    snprintf(tags->title, sizeof tags->title, "%.*s", (int)sizeof tags->title - 1, title);
}

bool ship_music_decode_supported(const char *name)
{
    const char *ext = name ? strrchr(name, '.') : NULL;
    return ext && !SDL_strcasecmp(ext, ".flac");
}

ShipMusicDecoder *ship_music_decode_open(const char *path, const char *name, ShipMusicTags *tags)
{
    if (!path || !ship_music_decode_supported(name)) return NULL;
    ShipMusicDecoder *decoder = calloc(1, sizeof *decoder);
    if (!decoder) return NULL;
    decoder->path = malloc(strlen(path) + 1);
    if (!decoder->path) {
        free(decoder);
        return NULL;
    }
    strcpy(decoder->path, path);
    if (tags) tags_from_name(name, tags);
    return decoder;
}

size_t ship_music_decode_read(ShipMusicDecoder *decoder, int16_t *stereo, size_t frames)
{
    if (!decoder || !frames) return 0;
    const ProfileSlot slot = profile_enter(PROFILE_MUSIC_READ);
    if (!decoder->started) {
        if (!ensure_started()) {
            profile_enter(slot);
            return 0;
        }
        char *copy = malloc(strlen(decoder->path) + 1);
        if (!copy) {
            profile_enter(slot);
            return 0;
        }
        strcpy(copy, decoder->path);
        decoder->started = true;
        SDL_LockMutex(lock);
        free(request_path);
        request_path = copy;
        request_generation = generation;
        request_pending = true;
        read_pos = write_pos;
        has_data = finished = failed = false;
        SDL_BroadcastCondition(wake);
        SDL_UnlockMutex(lock);
    }

    SDL_LockMutex(lock);
    if (failed && write_pos == read_pos) {
        SDL_UnlockMutex(lock);
        profile_enter(slot);
        return 0;
    }
    const uint32_t queued = write_pos - read_pos;
    const size_t n = frames < queued ? frames : queued;
    copy_out(stereo, read_pos, (uint32_t)n);
    read_pos += (uint32_t)n;
    size_t result = frames;
    if (finished) {
        result = n;
    } else if (n < frames) {
        memset(stereo + n * 2, 0, (frames - n) * 4);
        if (has_data) starved += (uint32_t)(frames - n);
    }
    SDL_UnlockMutex(lock);
    profile_enter(slot);
    return result;
}

void ship_music_decode_close(ShipMusicDecoder *decoder)
{
    if (!decoder) return;
    /* A handle opened only for its labels must not stop the track that plays. */
    if (decoder->started) {
        SDL_LockMutex(lock);
        generation++;
        read_pos = write_pos;
        has_data = finished = failed = false;
        SDL_BroadcastCondition(wake);
        SDL_UnlockMutex(lock);
    }
    free(decoder->path);
    free(decoder);
}

uint32_t music_stream_starved(void)
{
    if (!lock) return 0;
    SDL_LockMutex(lock);
    const uint32_t n = starved;
    starved = 0;
    SDL_UnlockMutex(lock);
    return n;
}
