/* Retail 80115f34/80118588/8011805c with native STR streaming.
 * Game-code notice: src/game/UPSTREAM_NOTICE. No CD controller or DMA. */
#include "game_main.h"
#include "asset.h"
#include "movie_stream.h"
#include "mdec.h"
#ifdef __EMSCRIPTEN__
#include "../web/asset.h"
#endif
#include "pal.h"
#include "startup_loading.h"
#include "vlc_decode.h"
#include "cd.h"
#include "str.h"
#include "wipe/pal.h"
#include <libetc.h>
#include "ship_abort.h"
#include <string.h>

/* Retail movie indices, in executable order (8016dbf8..8016dc30). */
const char *const ship_movie_names[5] = {
    "PSYGLEED.STR", "WO3.STR", "PSYG.STR", "CURLY44.STR", "CURLY44B.STR",
};

/* The retail drive keeps reading during the logos' fades. Their on-disc
 * order is PSYG -> PSYGLEED -> WO3; the remaining clips stop at file EOF. */
static const int continuation[5] = {1, -1, 0, -1, -1};
static struct {
    ShipGame *game;
    FILE *file;
    unsigned index;
    uint32_t lba; /* disc LBA at the start of the current image extent */
    uint32_t begin, next, end; /* sectors relative to the requested movie */
    bool exhausted;
} source;

static struct {
    uint8_t *pixels;
    size_t capacity;
    int pitch, height;
    uint32_t stamp;
    unsigned page;
} video;

static void video_begin(int width, int height, unsigned pages)
{
    video.pitch = width * 3;
    video.height = height;
    const size_t bytes = (size_t)video.pitch * height * pages;
    if (bytes > video.capacity) {
        uint8_t *pixels = realloc(video.pixels, bytes);
        if (!pixels) abort();
        video.pixels = pixels;
        video.capacity = bytes;
    }
    memset(video.pixels, 0, bytes);
    video.stamp = 0;
}

static void video_write(unsigned page, int x, int y, int row_bytes, int rows, const void *pixels)
{
    if (x < 0 || y < 0 || x >= video.pitch || y >= video.height) abort();
    const int width = row_bytes < video.pitch - x ? row_bytes : video.pitch - x;
    const int height = rows < video.height - y ? rows : video.height - y;
    uint8_t *out = video.pixels + ((size_t)page * video.height + y) * video.pitch + x;
    const uint8_t *in = pixels;
    for (int i = 0; i < height; ++i)
        memcpy(out + (size_t)i * video.pitch, in + (size_t)i * row_bytes, (size_t)width);
}

void ship_video_logo(const RECT *rectangle, const uint8_t *pixels)
{
    video_begin(640, 480, 1);
    video_write(0, rectangle->x * 2, rectangle->y, rectangle->w * 2, rectangle->h, pixels);
    video.page = 0;
    video.stamp = ship_psyz_display_puts();
}

const uint8_t *ship_video_display(uint32_t *stamp, uint32_t *pitch, int width, int height)
{
    if (!video.stamp || video.stamp != ship_psyz_display_puts()) return NULL;
    if (width * 3 > video.pitch || height > video.height) abort();
    *stamp = video.stamp;
    *pitch = (uint32_t)video.pitch;
    return video.pixels + (size_t)video.page * video.height * video.pitch;
}

void ship_video_close(void)
{
    free(video.pixels);
    memset(&video, 0, sizeof video);
}

void ship_video_hide(void)
{
    video.stamp = 0;
}

static void movie_open(unsigned index, uint32_t begin)
{
    const ShipDisc *disc = source.game->files.image_disc;
    const char *name = ship_movie_names[index];
    uint32_t sectors;
    if (disc) {
        int32_t lba;
        uint32_t bytes;
        if (!ship_disc_search(disc, name, &lba, &bytes) || !bytes || bytes % SHIP_FILE_SECTOR) {
            fprintf(stderr, "[G] missing or invalid STR extent: %s\n", name);
            abort();
        }
        source.lba = (uint32_t)lba;
        sectors = bytes / SHIP_FILE_SECTOR;
    } else {
        if (source.file) fclose(source.file);
        char path[sizeof source.game->root + 16];
        snprintf(path, sizeof path, "%s/%s", source.game->root, name);
#ifdef __EMSCRIPTEN__
        source.file = ship_web_asset_open(path);
#else
        source.file = fopen(path, "rb");
#endif
        if (!source.file) { perror(path); abort(); }
        long bytes;
        if (fseek(source.file, 0, SEEK_END) || (bytes = ftell(source.file)) <= 0 ||
            bytes % CD_MODE2_SECTOR || fseek(source.file, 0, SEEK_SET)) {
            fprintf(stderr, "[G] invalid STR file size: %s\n", path);
            abort();
        }
        sectors = (uint32_t)(bytes / CD_MODE2_SECTOR);
    }
    source.index = index;
    source.begin = source.next = begin;
    source.end = begin + sectors;
    source.exhausted = false;
}

bool cd_is_stream(uint32_t sector)
{
    while (sector >= source.end) {
        int next = continuation[source.index];
        if (next < 0) {
            source.exhausted = true;
            return false;
        }
        movie_open((unsigned)next, source.end);
    }
    return sector >= source.begin;
}

bool cd_read_mode2(uint32_t sector, uint32_t count, uint8_t *out)
{
    const ShipDisc *disc = source.game->files.image_disc;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t position = sector + i;
        if (!cd_is_stream(position)) return false;
        uint8_t *record = out + (size_t)i * CD_MODE2_SECTOR;
        uint32_t relative = position - source.begin;
        bool ok;
        if (disc) {
            ok = disc->read_extent(disc->image, source.lba + relative, CD_MODE2_SECTOR, true, record);
        } else {
            if (source.next != position && fseek(source.file, (long)relative * CD_MODE2_SECTOR, SEEK_SET)) {
                perror("movie seek"); abort();
            }
            ok = fread(record, CD_MODE2_SECTOR, 1, source.file) == 1;
        }
        if (!ok) {
            fprintf(stderr, "[G] truncated movie %s at record %u\n", ship_movie_names[source.index], relative);
            abort();
        }
        source.next = position + 1;
    }
    return true;
}

enum { VLC_WORDS = 0xf000 / 4, IMAGE_WORDS = 0xc0 * 96 / 4 };

typedef struct {
    MovieState movie;
    ShipMovieInput input;
    ShipVlc vlc;
    ShipVlcState saved;
    uint32_t limit;
    uint16_t coefficients[108];
    uint32_t runlevel[2][VLC_WORDS], image[2][IMAGE_WORDS];
    uint64_t first_tick;
    int32_t fade;
    unsigned index;
} MoviePlayback;

static void movie_next(MoviePlayback *play)
{
    StrFrame frame;
    while (!str_frame_at(ship_psyz_clock()->ticks, &frame)) {
        const ShipPsyzClock *clock = ship_psyz_clock();
        if (source.exhausted && (clock->ticks - play->first_tick) * 150 / PSX_CPU_HZ >=
                source.end) {
            /* 80118588's exhausted-stream restart, without CD commands. */
            movie_open(play->index, 0);
            play->first_tick = clock->ticks;
            str_stream_start(play->first_tick, 0, CDL_MODE_SPEED);
        }
        uint64_t deadline = str_next_deadline(clock->ticks);
        if (clock->next_field < deadline) deadline = clock->next_field;
        ship_psyz_advance_to(deadline);
    }
    const uint8_t *raw = frame.header;
    StHEADER header = {
        .id = ship_asset_u16(raw), .type = ship_asset_u16(raw + 2),
        .secCount = ship_asset_u16(raw + 4), .nSectors = ship_asset_u16(raw + 6),
        .frameCount = ship_asset_u32(raw + 8), .frameSize = ship_asset_u32(raw + 12),
        .width = ship_asset_u16(raw + 16), .height = ship_asset_u16(raw + 18),
        .dummy1 = ship_asset_u32(raw + 20), .dummy2 = ship_asset_u32(raw + 24),
    };
    CdIntToPos((int32_t)frame.lba, &header.loc);
    ship_movie_accept(&play->movie, &play->fade, &header);
    MovieState *movie = &play->movie;
    movie->vlc_id = !movie->vlc_id;
    if (ship_asset_u16(frame.data) > VLC_WORDS) {
        fprintf(stderr, "[G] movie run-level buffer overflow at frame %d\n", movie->frame);
        abort();
    }
    if (ship_vlc_decode(&play->vlc, (const uint32_t *)frame.data, play->runlevel[movie->vlc_id])) {
        fprintf(stderr, "[G] VLC decode unexpectedly suspended at movie frame %d, LBA %u\n",
                movie->frame, frame.lba);
        abort();
    }
}

/* Native completion of each MDEC column: identical rectangle, double-buffer
 * advancement and upload order, without guest callback addresses. */
static void movie_picture(MoviePlayback *play)
{
    MovieState *movie = &play->movie;
    const unsigned page = movie->index;
    const RECT display = movie->environments[page].disp;
    uint32_t *runlevel = play->runlevel[movie->vlc_id];
    runlevel[0] = (runlevel[0] & ~0x08000000u) | 0x02000000u;
    ship_mdec_in(runlevel[0], (const uint16_t *)(runlevel + 1), (runlevel[0] & 0xffffu) * 2);
    uint32_t words = (uint32_t)movie->slice_w * (((movie->slice_h - 1) / 16 + 1) << 3);
    if (words > IMAGE_WORDS) {
        fprintf(stderr, "[G] movie MDEC column too large: %u words at frame %d\n",
                words, movie->frame);
        abort();
    }
    do {
        RECT rectangle = {movie->current_x, movie->current_y, movie->slice_w, movie->slice_h};
        int32_t old = movie->img_id;
        ship_mdec_out(play->image[old], words);
        movie->img_id = !old;
        int32_t remainder = movie->buffers[movie->index].w % movie->slice_w;
        if (movie->first_column && remainder) {
            movie->first_column = 0;
            movie->current_x += remainder;
        } else {
            movie->current_x += movie->slice_w;
        }
        if (movie->current_x >= movie->buffers[movie->index].x + movie->buffers[movie->index].w) {
            movie->busy = movie->first_column = 1;
            movie->index = !movie->index;
            RECT *next = &movie->buffers[movie->index];
            next->x = movie->offset_x * 3 / 2 + movie->environments[movie->index].disp.x;
            next->y = movie->offset_y + movie->environments[movie->index].disp.y;
            movie->current_x = next->x;
            movie->current_y = next->y;
        }
        /* The first column may overlap the next by a few words. Keep the
         * decoder's byte offsets, including that overlap. */
        video_write(page, (rectangle.x - display.x) * 2, rectangle.y - display.y,
                    rectangle.w * 2, rectangle.h, play->image[old]);
        LoadImage(&rectangle, play->image[old]);
    } while (!movie->busy);
}

static int32_t game_movie_play(ShipGame *game, unsigned index, int16_t screen_adjust, bool honor_skip)
{
    static const int32_t fade_frames[5] = {0, 5, 0, 5, 5};
    static const int32_t heights[5] = {192, 155, 192, 155, 155};
    static const uint8_t volumes[5] = {0, 127, 127, 127, 127};
    if (index >= 5 || source.game) {
        fprintf(stderr, "[G] invalid movie start: index=%u, active=%d\n",
                index, source.game != NULL);
        abort();
    }
    MoviePlayback play;
    play.index = index;
    play.saved = (ShipVlcState){0};
    const ShipExecutableData *exe = &game->executable;
    for (unsigned i = 0; i < 108; ++i)
        play.coefficients[i] = ship_asset_u16(ship_executable_at(exe, 0x801785c8 + i * 2, 2));
    play.limit = 0x00ffffffu;
    /* 8015bdc4 builds the table in the scratchpad, which race effects share:
     * kind-3 particles read words the race never rewrites in full. */
    play.vlc = (ShipVlc){(uint16_t *)game->race.effects.scratch, play.coefficients, &play.limit, &play.saved};
    ship_vlc_build_table(&play.vlc);
    if (honor_skip && (game->port_settings.values.flags & LINK_SETTINGS_SKIP_MOVIES))
        return 1; /* the same front-end transition as dismissing the movie */

    source.game = game;
    movie_open(index, 0);
    DISPENV environments[2];
    for (unsigned i = 0; i < 2; ++i) {
        SetDefDispEnv(&environments[i], 0, (int32_t)i * 256, 480, 256);
        environments[i].isrgb24 = 1;
        environments[i].screen.x = game->display.display[0].screen.x + screen_adjust;
        environments[i].screen.y = game->display.display[0].screen.y;
        environments[i].disp.w = environments[i].disp.w * 2 / 3;
    }
    video_begin(320, 256, 2);
    const RECT clear[2] = {{0, 0, 512, 256}, {0, 256, 512, 256}};
    ship_startup_clear(clear);
    play.movie = (MovieState){0};
    play.fade = 0;
    MovieState *movie = &play.movie;
    movie->index = game->presentation.page ^ 1;
    movie->scaled = movie->first_column = 1;
    movie->environments = environments;
    movie->end = (int32_t)source.end;
    movie->fade_frames = fade_frames[index];
    for (unsigned i = 0; i < 2; ++i) {
        movie->vlc_size[i] = VLC_WORDS;
        movie->vlc_buf[i] = (u_long *)play.runlevel[i];
        movie->img_buf[i] = (u_long *)play.image[i];
    }
    play.input = (ShipMovieInput){&game->poll, &game->frame, heights[index], &game->movie_buttons};
    ship_movie_input(&play.input, 0, &movie->offset_x, &movie->offset_y);
    for (unsigned i = 0; i < 2; ++i) {
        movie->buffers[i].x = movie->offset_x * 3 / 2 + environments[i].disp.x;
        movie->buffers[i].y = movie->offset_y + environments[i].disp.y;
    }
    movie->current_x = movie->buffers[movie->index].x;
    movie->current_y = movie->buffers[movie->index].y;
    movie->slice_w = 24;
    for (unsigned i = 0; i < 2; ++i) {
        uint32_t address = i ? 0x8017a600u : 0x8017a57cu;
        const uint8_t *table = ship_executable_at(exe, address, 132);
        uint16_t param[64];
        for (unsigned k = 0; k < 64; ++k) param[k] = ship_asset_u16(table + 4 + k * 2);
        ship_mdec_in(ship_asset_u32(table), param, 64);
    }
    VSync(3);
    play.first_tick = ship_psyz_clock()->ticks;
    str_stream_start(play.first_tick, 0, CDL_MODE_SPEED);
    movie_next(&play);
    movie->state = 0;
    ship_sound_cd_volume(&game->sound, volumes[index]);
    do {
        movie_picture(&play);
        movie_next(&play);
        movie->busy = 0;
        VSync(0);
        game->presentation.page ^= 1;
        PutDispEnv(&environments[game->presentation.page]);
        video.page = game->presentation.page;
        video.stamp = ship_psyz_display_puts();
        SetDispMask(1);
        if (play.fade) {
            int32_t level = volumes[index] * (4 - play.fade) / 4;
            ship_sound_cd_volume(&game->sound, (uint8_t)(level < 0 ? 0 : level));
            if (play.fade == movie->fade_frames + 4) movie->state += 2;
            ++play.fade;
        }
        if (ship_movie_input(&play.input, movie->frame, &movie->offset_x, &movie->offset_y) && !play.fade)
            play.fade = 1;
    } while (movie->state <= 0);
    ship_video_hide();
    str_pause();
    if (source.file) fclose(source.file);
    memset(&source, 0, sizeof source);
    return movie->state == 2;
}

int32_t ship_game_movie(ShipGame *game, unsigned index)
{
    return game_movie_play(game, index, -6, true);
}

void ship_game_movie_cheat(ShipGame *game)
{
    game_movie_play(game, 3, -6, false);
    game_movie_play(game, 4, -6, false);
}

int32_t ship_game_reward_movie(ShipGame *game, unsigned index)
{
    int32_t result = game_movie_play(game, index, 0, true);
    for (unsigned i = 0; i < 2; ++i)
        for (unsigned j = 0; j < 750; ++j)
            SetPolyFT4(&game->frame.buffers[i].quads[j]);
    return result;
}
