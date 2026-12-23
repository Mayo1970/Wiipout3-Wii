/* Retail main 80116128. Game-code notice: src/game/UPSTREAM_NOTICE. */
#include "game_main.h"
#include "cheats.h"
#include "cpu_profile.h"
#include "asset.h"
#include "cd_audio.h"
#include "heap.h"
#include "pal.h"
#include "gte_state.h"
#include "startup_loading.h"
#include "movie_stream.h"
#include "game_state.h"
#include "control_map.h"
#include "race_selection.h"
#include "resident_game.h"
#include "ship_control.h"
#include "start_control.h"
#include "camera_player.h"
#include "nfe_state.h"
#include "settings_game.h"
#include "card.h"
#include "cdda.h"
#include "wipe/spu.h"
#include <libapi.h>
#include <libetc.h>
#include <libgpu.h>
#include <stdio.h>
#include "ship_abort.h"
#include <string.h>
#include <stdlib.h>

/* Retail 8016ce4c and 8016dbf0. */
static const RECT startup_clear[2] = {{0, 0, 1024, 256}, {0, 256, 1024, 256}};
static const RECT logo_rect = {115, 213, 729, 54};
/* Retail language selectors 0..5 and the end of the startup-data prefix that
 * bounds every table's walk. */
static const uint32_t language_tables[6] = {
    0x8004d208, 0x8004b4f4, 0x80049bf0, 0x8004eeec, 0x80048004, 0x80050c30,
};
enum { LOGO = 0x80053ddc, SAMPLE_TABLE = 0x80067168, STARTUP_END = 0x80053dc8 };
/* Retail initialized data: pad calibration, palette rectangles and bounds. */
enum { PAD_CALIBRATION = 0x80175d64, PALETTE_RECTS = 0x8017487c, PALETTE_BOUNDS = 0x8017489c };
/* Glyph widths: font18, font8, font8 mode 1, font9 mode 1, font16, font8 mode 2. */
static const uint32_t glyph_widths[6] = {0x80173c74, 0x80173cd8, 0x80173de8, 0x80173d30, 0x80173ea0, 0x80173f0c};
/* Startup banks in the temp-heap prefix: font bank, the 14 HUD banks, model
 * banks/images/models, route, effect, droid and shadow data. */
enum { FONT_BANK = 0x8003c010, ROUTE_IMAGE = 0x80047980, DROID_BANK = 0x8003804c,
       DROID_MODEL = 0x80053010, SHADOW_PIXELS = 0x8003484c };
static const uint32_t hud_banks[14] = {
    0x80042650, 0x800427d8, 0x80042a34, 0x800423bc, 0x80042bd8, 0x80042354, 0x80042434,
    0x80042494, 0x800424d8, 0x800425c8, 0x80042c34, 0x80043768, 0x800463c8, 0x800421d0,
};
static const uint32_t model_banks[6] = {0x800467a4, 0x800466c4, 0x80046470, 0x80046510, 0x800465b4, 0x8004663c};
static const uint32_t model_images[2] = {0x80047140, 0x80047dc0};
static const uint32_t models[5] = {0x80052744, 0x80052458, 0x80052b1c, 0x80052e90, 0x80052d0c};
static const uint32_t effect_banks[4] = {0x800390e4, 0x8003a510, 0x8003b308, 0x8003bd38};
/* 8016e0a4/8016e0b0: default roster names. */
enum { ROSTER_NAMES = 0x8016e0a4 };

static size_t heap_bytes(size_t bytes) { return bytes / sizeof(heap_blk) * sizeof(heap_blk); }

bool ship_game_open(ShipGame *game, const char *assets)
{
    return ship_game_open_source(game, assets, NULL);
}

bool ship_game_open_source(ShipGame *game, const char *assets, ShipDisc *image)
{
    memset(game, 0, sizeof *game);
    if (image) {
        game->disc = *image;
        *image = (ShipDisc){0};
        game->files.image_disc = &game->disc;
    } else {
        char manifest[1100];
        if ((size_t)snprintf(game->root, sizeof game->root, "%s/files", assets) >= sizeof game->root ||
            (size_t)snprintf(manifest, sizeof manifest, "%s/manifest.txt", assets) >= sizeof manifest) {
            fprintf(stderr, "[G] assets directory path is too long: '%s'\n", assets);
            return false;
        }
        game->files.root = game->root;
        if (!ship_disc_open(&game->disc, manifest)) {
            fprintf(stderr, "[G] missing or invalid asset manifest: '%s'\n"
                    "[G] Extract your game disc with: ship3out <assets-dir> --import <disc.cue|disc.chd>\n", manifest);
            return false;
        }
    }
    if (!ship_executable_load(&game->executable, &game->files, "\\SCES_028.45;1")) {
        if (image) {
            fprintf(stderr, "[G] missing or invalid game executable on disc: 'SCES_028.45'\n");
        } else {
            fprintf(stderr, "[G] missing or invalid game executable: '%s/SCES_028.45'\n"
                    "[G] Extract your game disc with: ship3out <assets-dir> --import <disc.cue|disc.chd>\n", game->root);
        }
        ship_disc_close(&game->disc);
        return false;
    }
    const ShipExecutableData *exe = &game->executable;
    memcpy(game->frontend.classes, ship_executable_at(exe, 0x80173950, 3 * 32), 3 * 32);
    memcpy(game->frontend.medals, ship_executable_at(exe, 0x801739b0, 4 * 32), 4 * 32);
    game->record_color = ship_executable_word(exe, 0x8017be9c);
    game->random_master = ship_executable_word(exe, 0x80173a90);
    game->random_pickup = (int32_t)ship_executable_word(exe, 0x80173a98);
    game->race.speed_scale = (int32_t)ship_executable_word(exe, 0x80173af8);
    game->race.quit_claim = ship_executable_word(exe, 0x80175f90);
    memcpy(game->race.classes, ship_executable_at(exe, 0x801734ac, sizeof game->race.classes),
           sizeof game->race.classes); /* racer_class_by_slot: race setup fills only grid slots */
    ShipGameRace *race = &game->race;
    race->physics_shift = (int32_t)ship_executable_word(exe, 0x80173afc);
    race->start_timer = (int32_t)ship_executable_word(exe, 0x80175cd4);
    race->steering_divisor = *ship_executable_at(exe, 0x80173abe, 1);
    race->energy_cheat = *ship_executable_at(exe, 0x80175cd9, 1);
    race->burst_alternation = *ship_executable_at(exe, 0x801785c4, 1);
    for (unsigned i = 0; i < 13; ++i)
        race->durations[i] = (int32_t)ship_executable_word(exe, 0x8017839c + i * 4);
    race->timing.pulse_clock = (int32_t)ship_executable_word(exe, 0x80174830);
    race->timing.ticks = (int32_t)ship_executable_word(exe, 0x80173ae8);
    race->fade_value = (int32_t)ship_executable_word(exe, 0x80175f70);
    game->game_renderer.frame = ship_executable_word(exe, 0x801762cc);
    for (unsigned i = 0; i < 2; ++i)
        game->game_renderer.directions[i] = (int16_t)ship_asset_u16(ship_executable_at(exe, 0x801762dc + i * 2, 2));
    race->elimination_active = *ship_executable_at(exe, 0x80175f48, 1);
    race->round = *ship_executable_at(exe, 0x801749a8, 1);
    race->event_clock = (ShipEventClock){
        (int32_t)ship_executable_word(exe, 0x801732ec), (int32_t)ship_executable_word(exe, 0x801732e8),
        (int32_t)ship_executable_word(exe, 0x801732e4), (int32_t)ship_executable_word(exe, 0x801732f0)};
    race->droid_clock = (int16_t)ship_asset_u16(ship_executable_at(exe, 0x80173338, 2));
    race->effects_update.progress = (int32_t)ship_executable_word(exe, 0x801762c0);
    race->effects_update.lightning = (int32_t)ship_executable_word(exe, 0x80176284);
    race->effects_update.lightning_remaining = (int32_t)ship_executable_word(exe, 0x80176288);
    race->glow_level = (int32_t)ship_executable_word(exe, 0x80175ec0);
    race->glow_step = (int32_t)ship_executable_word(exe, 0x80175ec4);
    race->dim_step = (int32_t)ship_executable_word(exe, 0x80175ef4);
    race->pause_initial = *ship_executable_at(exe, 0x80175ef2, 1);
    race->hud_mode = (int32_t)ship_executable_word(exe, 0x80173f98);
    for (unsigned i = 0; i < 6; ++i)
        race->cockpit_offsets[i] = (int32_t)ship_executable_word(exe, 0x8017628c + i * 4);
    race->trail_shade = (int32_t)ship_executable_word(exe, 0x80176324);
    race->effect_aspect = (int32_t)ship_executable_word(exe, 0x80173af0);
    for (unsigned i = 0; i < 4; ++i)
        race->menu_columns[i] = (int32_t)ship_executable_word(exe, 0x80175ef8 + i * 4);
    for (unsigned i = 0; i < 16; ++i)
        race->menu_rows[i] = (int32_t)ship_executable_word(exe, 0x80175f08 + i * 4);
    game->frontend.screen = (int32_t)ship_executable_word(exe, 0x801757b0);
    game->frontend.race_mode = (int32_t)ship_executable_word(exe, 0x80175814);
    game->frontend.menu_counter = (int32_t)ship_executable_word(exe, 0x80175810);
    game->frontend.link_mode = (int32_t)ship_executable_word(exe, 0x80175818);
    game->frontend.attract_shown = *ship_executable_at(exe, 0x80173ab4, 1);
    game->frontend.attract_phase = *ship_executable_at(exe, 0x80175820, 1);
    game->frontend.attract_movie = *ship_executable_at(exe, 0x8017580f, 1);
    game->frontend.attract_course = *ship_executable_at(exe, 0x8017580e, 1);
    game->frontend.attract_return = (int32_t)ship_executable_word(exe, 0x8017581c);
    game->frontend.loaded = *ship_executable_at(exe, 0x80175b80, 1);
    game->frontend.result_pending = *ship_executable_at(exe, 0x80175785, 1);
    memcpy(game->frontend.player_names, ship_executable_at(exe, 0x80173424, 12 * 9), 12 * 9);
    game->frontend.movie_state = *ship_executable_at(exe, 0x80175780, 1);
    game->frontend.special_reward = *ship_executable_at(exe, 0x80175ebc, 1);
    game->frontend.input_pending = *ship_executable_at(exe, 0x80175ce4, 1);
    game->frontend.input_latched = (int8_t)*ship_executable_at(exe, 0x80175ce5, 1);
    game->frontend.fade = ship_asset_u16(ship_executable_at(exe, 0x8017577a, 2));
    memcpy(game->frontend.splash_blink, ship_executable_at(exe, 0x8017be54, 2), 2);
    memcpy(game->frontend.link_blink, ship_executable_at(exe, 0x8017be90, 2), 2);
    game->text_shade = (int32_t)ship_executable_word(exe, 0x80173f9c);
    game->presentation = (ShipFramePresentation){
        .frame = &game->frame, .display = &game->display, .racers = race_racers,
        .racer_count = 15, .sound = &game->sound, .countdown = &race_countdown_state,
    };
    game->music.cursor = 1;
    for (unsigned port = 0; port < 2; ++port) {
        ShipFrontendCards *cards = &game->frontend.cards;
        cards->previous[port] = (int32_t)ship_executable_word(exe, 0x801757dc + 4 * port);
        cards->polls[port] = (int32_t)ship_executable_word(exe, 0x801757e4 + 4 * port);
        cards->scanned[port] = *ship_executable_at(exe, 0x80175b84 + port, 1);
        cards->overflow[port] = *ship_executable_at(exe, 0x80175b86 + port, 1);
        cards->flags[port] = (int16_t)ship_asset_u16(ship_executable_at(exe, 0x80175b88 + 2 * port, 2));
        cards->ready[port] = (int32_t)ship_executable_word(exe, 0x80175b8c + 4 * port);
    }

    /* Retail initialized scalars: frame 8017332c/80173328, sound volumes
     * 80175e70..72, mute ticks 80175ea0, SpuInit mode 8017623c, display
     * mode 80173c3c, listener tracking 80176240/80176258 and current
     * textures 801748ac/b0. Everything else starts zero, as retail BSS. */
    game->frame.count = 2;
    game->frame.enabled = 1;
    game->sound.cd_volume = 255;
    game->sound.master_volume[0] = game->sound.master_volume[1] = 255;
    game->sound.mute_ticks = 4;
    game->sound_mode = 1;
    game->display_mode = 2;
    game->sound_geometry.tracking[0].changed = game->sound_geometry.tracking[1].changed = 1;
    for (unsigned i = 0; i < 8; ++i) {
        const uint8_t *c = ship_executable_at(exe, PAD_CALIBRATION + i * 16, 16);
        int16_t v[8];
        for (unsigned k = 0; k < 8; ++k) v[k] = (int16_t)ship_asset_u16(c + 2 * k);
        game->poll.calibration[i] = (ShipPadCalibration){v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7]};
    }
    game->textures = (ShipTextureStore){
        .textures = game->texture_table, .capacity = sizeof game->texture_table / sizeof *game->texture_table,
        .current_a = -1, .current_b = -1,
        .alternate_palettes = game->alternate_palettes, .alternate_capacity = 60,
    };
    for (unsigned i = 0; i < 8; ++i) {
        const uint8_t *rect = ship_executable_at(exe, PALETTE_RECTS + i * 4, 4);
        game->textures.palette_rects[i][0] = (s16)ship_asset_u16(rect);
        game->textures.palette_rects[i][1] = (s16)ship_asset_u16(rect + 2);
        game->textures.palette_bounds[i] = (s16)ship_asset_u16(ship_executable_at(exe, PALETTE_BOUNDS + i * 2, 2));
    }
    game->texture_batch = (ShipTextureBatch){.images = game->texture_images, .capacity = 400};
    for (unsigned i = 0; i < 6; ++i)
        game->fonts.layouts.widths[i] = ship_executable_at(exe, glyph_widths[i], 200);

    for (unsigned i = 0; i < 64; ++i) {
        uint32_t address = ship_executable_word(exe, SAMPLE_TABLE + i * 4);
        if (!address) break;
        /* Upload transfers the payload rounded up to 64 bytes. */
        uint32_t payload = (ship_asset_be32(ship_executable_at(exe, address, 48) + 12) + 63u) & ~63u;
        game->samples[i] = ship_executable_at(exe, address, 48 + payload);
    }
    for (unsigned i = 0; i < 6; ++i) {
        game->language.tables[i] = ship_executable_at(exe, language_tables[i], STARTUP_END - language_tables[i]);
        game->language.table_bytes[i] = STARTUP_END - language_tables[i];
    }

    for (unsigned i = 0; i < 2; ++i) {
        game->display.ot[i] = game->ot[i];
        game->display.packets[i] = game->packets[i];
        game->frame.buffers[i].ot = game->ot[i];
        game->frame.buffers[i].packets = game->packets[i];
    }
    game->display.packet_capacity = sizeof game->packets[0];
    game->controller.poll = &game->poll;
    game->controller.frame = &game->frame;
    game->frame.renderer = &game->renderer;
    game->frame.loading = &game->resources.loading;
    game->renderer.gte = &game->gte;
    /* InitGeom sets COP2 control registers, not the core's reciprocal table. */
    gte_reset(&game->gte);
    game->previous_gte = ship_psyz_gte_bind(&game->gte);
    if (ship_frame_bind(&game->frame) || ship_controller_bind(&game->controller)) abort();
    game->loading = (ShipLoadingScreen){
        .resources = &game->resources, .presentation = &game->presentation,
        .text = &game->fonts.renderer.base,
    };
    if (ship_loading_bind(&game->loading)) abort();
    const char *music_assets = getenv("SHIP3OUT_MUSIC_ASSETS");
#ifdef __ANDROID__
    /* Opening every cached document through its provider stalls startup. */
    const bool verify_music = false;
#else
    const bool verify_music = true;
#endif
    ship_music_playlist_open(&game->playlist, &game->disc, image && music_assets ? NULL : assets, music_assets, verify_music);
    return true;
}

void ship_game_close(ShipGame *game)
{
    if (ship_controller_bind(NULL) != &game->controller || ship_frame_bind(NULL) != &game->frame) abort();
    if (ship_loading_bind(NULL) != &game->loading) abort();
    ship_trial_close(&game->frontend.trial);
    ship_recording_browser_close(&game->frontend.recordings);
    free(game->race.animations.scripts);
    free(game->race.animations.copies);
    ship_archive_close();
    if (ship_psyz_gte_bind(game->previous_gte) != &game->gte) abort();
    cdda_stop();
    ship_music_playlist_close(&game->playlist);
    free(game->shuffle_order);
    ship_executable_free(&game->executable);
    for (unsigned i = 0; i < SHIP_FILE_HANDLES; i++)
        ship_file_close(&game->files.handles[i]);
    ship_disc_close(&game->disc);
}

static void audio_run(unsigned frames)
{
    const ShipCpuPhase previous = ship_cpu_enter(SHIP_CPU_AUDIO);
    int16_t pcm[256 * 2];
    while (frames) {
        const unsigned count = frames > 256 ? 256 : frames;
        const size_t got = cdda_take_raw(pcm, count);
        ship_psyz_cd_mix(pcm, got);
        /* Short or stopped CD input is silent; the SPU voices still advance. */
        memset(pcm + got * 2, 0, (count - got) * 2 * sizeof *pcm);
        spu_run_cd(pcm, count);
        frames -= count;
    }
    ship_cpu_enter(previous);
}

void ship_game_boot(ShipGame *game, uint32_t music_seed)
{
    ship_psyz_clock_reset();
    ship_psyz_audio_start(audio_run);

    ResetCallback();
    ResetGraph(0);
    SetGraphDebug(0);
    ship_startup_clear(startup_clear);
    VSync(4);
    VSync(0);
    SetDispMask(1);
    VSync(4);
    game->display.display[0].screen.x = 16;
    game->display.display[0].screen.y = 18;
    const uint32_t flags = game->port_settings.values.flags;
    const bool skip_presents = (flags & (LINK_SETTINGS_GAME_MENU | LINK_SETTINGS_SKIP_MOVIES)) ==
        (LINK_SETTINGS_GAME_MENU | LINK_SETTINGS_SKIP_MOVIES);
    if (!skip_presents) {
        DISPENV display;
        SetDefDispEnv(&display, 0, 0, 960, 480);
        display.isrgb24 = 1;
        display.screen.x = 16;
        display.screen.y = 18;
        display.disp.w = display.disp.w * 2 / 3;
        PutDispEnv(&display);
        for (unsigned i = 0; i < 10; ++i) VSync(4);
        RECT logo = logo_rect;
        uint8_t *pixels = ship_executable_at(&game->executable, LOGO, (uint32_t)logo.w * logo.h * 2);
        LoadImage(&logo, pixels);
        DrawSync(0);
        ship_video_logo(&logo, pixels);
        VSync(0);
    }

    for (unsigned i = 0; i < sizeof ship_movie_names / sizeof *ship_movie_names; ++i)
        ship_movie_sectors(&game->disc, ship_movie_names[i], &game->movie_start[i], &game->movie_end[i]);
    ship_heap_init(game->temp_heap, (u32)heap_bytes(sizeof game->temp_heap),
                   game->main_heap, (u32)heap_bytes(sizeof game->main_heap));
    if (!skip_presents)
        for (unsigned i = 0; i < 120; ++i) VSync(0);

    ship_video_hide();
    ship_startup_clear(startup_clear);
    ship_display_init(&game->display);
    ShipSoundStartup startup = {
        .sound = &game->sound, .sample_map = game->spatial.samples,
        .current = game->spatial.current, .target = game->spatial.target,
        .random = &game->sound_random, .mode = game->sound_mode,
        .allocation_records = game->spu_records, .samples = game->samples,
    };
    ship_sound_startup(&startup);
    /* Retail's playlist has its own root-counter seed, separate from BIOS rand. */
    if (music_seed) game->sound_random = music_seed;
    ship_controller_install(&game->controller, (game->port_settings.values.flags & LINK_SETTINGS_ENABLED) != 0);
    ship_controller_delay(&game->poll, &game->frame, 0);
    ship_sound_output_mode(&game->sound, 2, (ShipSoundExternal){0});
    ship_heap_reset(ship_active_heap, NULL);
    /* The small embedded pools serve boot's display/controller setup only.
     * Runtime buffers need native-width packets/polygons and heap ownership
     * compatible with ship_frame_resize. Main's reset above precedes them. */
    ship_frame_enter(&game->frame);
    const int32_t buffers = game->frame.count;
    game->frame.count = 0;
    ship_frame_resize(&game->frame, ship_active_heap, buffers);
    for (int32_t i = 0; i < buffers; ++i) {
        game->display.ot[i] = game->frame.buffers[i].ot;
        game->display.packets[i] = game->frame.buffers[i].packets;
    }
    game->display.packet_capacity = SHIP_FRAME_PACKET_BYTES;
    ship_frame_leave(&game->frame);
    const unsigned language = (game->port_settings.values.flags & LINK_SETTINGS_LANGUAGE_MASK) >>
        LINK_SETTINGS_LANGUAGE_SHIFT;
    if (language && language <= 5) {
        game->display_mode = (int32_t)language - 1;
        if (game->frontend.screen == 1) game->frontend.screen = 0;
    }
    ship_language_select(&game->language, (u32)game->display_mode);
}

static ShipGame *resources_game(const ShipResourceRuntime *runtime)
{
    return (ShipGame *)(void *)((uint8_t *)(uintptr_t)runtime - offsetof(ShipGame, resources));
}
static void resource_callback(void *context)
{
    const ShipResourceRuntime *runtime = context;
    if (runtime->callback) runtime->callback();
}
/* The shared resource runtime keeps scalar copies of the frame owner. */
static void resources_publish(const ShipResourceRuntime *runtime)
{
    ShipGame *game = resources_game(runtime);
    ShipFrame *frame = &game->frame;
    void (*callback)(void *) = runtime->callback ? resource_callback : NULL;
    if (game->controller.callback != callback)
        ship_controller_callback(&game->controller, callback, &game->resources);
    frame->index = runtime->display_buffer;
    frame->head = runtime->display_ready;
    frame->tail = runtime->draw_buffer;
    frame->busy = runtime->frame_busy;
    frame->fields = runtime->frame_advance;
    frame->enabled = runtime->frame_stopped;
    frame->period = runtime->frame_mode;
    frame->nesting = runtime->critical_depth;
    for (unsigned i = 0; i < 2; ++i) frame->buffers[i].claimed = game->view_status[i];
}
ShipResourceRuntime *ship_game_resources(ShipGame *game)
{
    ShipResourceRuntime *runtime = &game->resources;
    const ShipFrame *frame = &game->frame;
    for (unsigned i = 0; i < 2; ++i) {
        game->resource_tables[i] = frame->buffers[i].ot;
        game->view_status[i] = frame->buffers[i].claimed;
    }
    runtime->frame_busy = frame->busy;
    runtime->frame_advance = frame->fields;
    runtime->frame_stopped = frame->enabled;
    runtime->frame_mode = frame->period;
    runtime->view_count = frame->count;
    runtime->view_status = game->view_status;
    runtime->ordering_tables = game->resource_tables;
    runtime->display_buffer = (s16)frame->index;
    runtime->display_ready = frame->head;
    runtime->draw_buffer = frame->tail;
    runtime->critical_depth = frame->nesting;
    runtime->live_frame_busy = &game->frame.busy;
    runtime->publish = resources_publish;
    return runtime;
}

/* 80115730 without its SIO reset. Its store through DAT_801d1bd4+0xb1ce
 * happens while that menu pointer is still null (kernel RAM); native has no
 * menu block yet and nothing reads that address. */
void ship_game_session_reset(void)
{
    race_countdown_state.halt = 3;
    countdown_seconds = countdown_frames = 0;
    race_link_enabled = 0;
    serial_link_phase = 0;
    race_link_mode = 2;
    menu_state_93c = 0;
    DAT_801d1b24 = serial_link_probe_frames = DAT_801d1b28 = serial_link_reset_halfword = 0;
    serial_link_cts_sample = serial_link_dsr_sample = 0;
    serial_link_previous_cts_sample = serial_link_previous_dsr_sample = 0;
    serial_link_dtr_toggle = serial_link_rts_toggle = 0;
}

void ship_game_startup(ShipGame *game)
{
    const ShipExecutableData *exe = &game->executable;
    race_link_mode = 2;
    ship_game_session_reset();
    race_primary_racer_index = ship_racer_primary(race_link_mode, race_link_enabled);
    race_secondary_racer_index = ship_racer_secondary(race_split_screen, race_link_enabled, race_link_mode);
    race_remote_primary_index = race_remote_secondary_index = -1;
    race_phase = 99;

    /* 801339a4. Handlers are identities, as for native physics; the race
     * reinstalls them (80134014) before any is dispatched. */
    game->game_renderer.renderer = &game->renderer;
    game->renderer.shared = game->race.effects.scratch;
    int32_t cls = racer_class_index;
    game->racers = (ShipRacerRuntime){
        .racers = race_racers, .capacity = 15, .count = race_racer_count, .ships = race_ships,
        .display = &game->display, .game = &game->game_renderer, .hud = &game->hud_packets,
        .parameters = {racer_class_projection_width[cls], racer_class_projection_scale_x[cls], racer_class_camera_left[cls],
                       racer_class_camera_right[cls], racer_class_projection_height[cls], racer_class_projection_scale_y[cls]},
        .callbacks = {.camera = (void (*)(ViewCamera *, Racer *))(void (*)(void))ship_camera_countdown,
                      .player = (void (*)(Ship *, int32_t, int32_t, ControlState *))(void (*)(void))ship_start_control,
                      .ai = (void (*)(Ship *, int32_t))(void (*)(void))ship_ai_hover},
        .tracking = &race_camera_tracking, .primary = race_primary_racer_index, .secondary = race_secondary_racer_index,
        .excluded = {race_remote_primary_index, race_remote_secondary_index}, .viewport_mode = race_split_screen,
        .race_mode = race_phase, .participant_mode = race_link_mode,
        .entrant_slots = racer_ship_by_slot, .entrant_count = game->entry.entrant_count,
        .selected = race_primary_racer, .active = race_active_racer, .extra = race_secondary_racer,
    };
    ship_racers_allocate(&game->racers, 15);
    race_racer_count = game->racers.count;
    race_primary_racer = game->racers.selected;
    race_secondary_racer = game->racers.extra;
    race_active_racer = game->racers.active;

    ship_control_map_defaults(&game->controls);
    ship_control_hold(race_primary_racer, &race_countdown_state);
    menu_mode = 0;
    ship_light_back_color();
    ship_light_color_identity();
    ship_light_matrix_identity();
    race_roster_entry = &game->entry;
    texture_slot_count = 0x113;

    /* 80104ac4 without the loading screen: native loads do not wait on
     * the disc, so no loading callback is installed. */
    game->textures.count = (s16)texture_slot_count;
    ShipStartupFonts fonts = {
        .fonts = &game->fonts, .textures = &game->textures, .batch = &game->texture_batch,
        .bank = ship_executable_at(exe, FONT_BANK, STARTUP_END - FONT_BANK),
        .packets = game->text_packets, .runtime = ship_game_resources(game),
        .display = &game->display, .hud = &game->hud,
    };
    for (unsigned i = 0; i < 14; ++i)
        fonts.hud_banks[i] = ship_executable_at(exe, hud_banks[i], STARTUP_END - hud_banks[i]);
    ship_startup_fonts_load(&fonts);
    texture_slot_count = (uint16_t)game->textures.count;

    ship_movie_toc(&game->disc, game->music_toc, &game->music_toc_count);
    ShipSoundGeometry *geometry = &game->sound_geometry;
    geometry->racers = race_racers;
    geometry->ships = race_ships;
    geometry->selected[0] = race_primary_racer_index;
    geometry->selected[1] = race_secondary_racer_index;
    game->sound_engine.reverb_blocked = race_split_screen;
    ship_sound_engine_start(&game->sound, &game->spatial, geometry, &game->sound_engine);
    /* BIOS srand: the seed is root counter 1 (horizontal blanks). */
    game->bios_random.state = (uint32_t)(uint16_t)GetRCnt(RCntCNT1);
    ship_roster_defaults(&game->entry, &frontend_code_state, &game->poll, &game->bios_random,
                         (const char *)ship_executable_at(exe, ROSTER_NAMES, 12),
                         (const char *)ship_executable_at(exe, ROSTER_NAMES + 12, 12));
    race_replay_target_index = 1;
    game->entry.speed_class = 0;
    race_phase = 99;
    race_split_screen = 0;
    game->entry.startup_tag = (s32)0x88387887;
    ship_control_map_defaults(&game->controls);
    ship_game_card_defaults(game);
    ship_settings_original_apply(game, &game->port_settings.original);
    ship_settings_original_read(game, &game->port_settings.kept);

    game->textures.count = (s16)texture_slot_count;
    game->models = (ShipStartupModels){
        .textures = &game->textures, .batch = &game->texture_batch,
        .loader = {.embedded_transform = model_uses_embedded_transform, .mirror_x = event_script_flags},
        .random = game->random_entries, .rng = &cosmetic_random,
    };
    for (unsigned i = 0; i < 6; ++i)
        game->models.banks[i] = ship_executable_at(exe, model_banks[i], STARTUP_END - model_banks[i]);
    for (unsigned i = 0; i < 2; ++i)
        game->models.images[i] = ship_executable_at(exe, model_images[i], STARTUP_END - model_images[i]);
    for (unsigned i = 0; i < 5; ++i) {
        uint32_t size = ship_executable_word(exe, models[i] - 4);
        game->models.models[i] = (ShipStartupModel){ship_executable_at(exe, models[i], size), size};
    }
    /* Animation track index is roster byte 2 (retail reads DAT_801d1b7c[2]). */
    game->animations = (ShipAnimationAssets){.track_index = (u8)((u32)game->entry.startup_tag >> 16)};
    game->assets = (ShipStartupAssets){
        .frame = &game->frame, .models = &game->models, .animations = &game->animations,
        .droid = &game->droid,
        .route_image = ship_executable_at(exe, ROUTE_IMAGE, STARTUP_END - ROUTE_IMAGE),
        .droid_bank = ship_executable_at(exe, DROID_BANK, STARTUP_END - DROID_BANK),
        .droid_model = ship_executable_at(exe, DROID_MODEL, STARTUP_END - DROID_MODEL),
        .shadow_pixels = ship_executable_at(exe, SHADOW_PIXELS, STARTUP_END - SHADOW_PIXELS),
    };
    for (unsigned i = 0; i < 4; ++i)
        game->assets.effect_banks[i] = ship_executable_at(exe, effect_banks[i], STARTUP_END - effect_banks[i]);
    ship_startup_assets_load(&game->assets);
    memcpy(game->race.gate.texture_indices_or_position_base, &game->models.position_base, sizeof game->models.position_base);
    race_ships = game->assets.ships;
    game->sound_geometry.ships = game->assets.ships;
    rescue_droid_texture_base = game->assets.droid_base;
    texture_slot_count = (uint16_t)game->textures.count;
    DrawSync(0);
}

void ship_game_frontend_open(ShipGame *game)
{
    if (!game->frontend.loaded) return;
    /* 800e0220. InitCARD (8015fd9c) and 8015fe2c: ChangeClearPAD and the
     * field wait have no native part, the BIOS patches none, and native has
     * no GS work base, so InitCARD2 gets retail's 0. */
    ship_controller_stop(&game->controller);
    InitCARD2(0);
    StartCARD2();
    _bu_init();
    ship_controller_install(&game->controller, (game->port_settings.values.flags & LINK_SETTINGS_ENABLED) != 0);

    ship_frontend_state_reset(&player_profile, &frontend_code_state, (uint8_t *)&race_cheat_flags);
    ship_cheats_apply(game);
    ship_frontend_card_events_open(game->frontend.cards.software, game->frontend.cards.hardware);
    /* 800df694 with retail's five (slot, mode) pairs: names 80175ae4 and
     * times 80175824 from the data section; only slot -1 writes. */
    enum { PILOT_NAMES = 0x80175ae4, RECORD_TIMES = 0x80175824 };
    const char (*names)[9] = (const char (*)[9])ship_executable_at(&game->executable, PILOT_NAMES, 17 * 9);
    const uint8_t *packed = ship_executable_at(&game->executable, RECORD_TIMES, 22 * 4 * 4 * 2);
    int16_t times[22][4][4];
    for (unsigned i = 0; i < 22 * 4 * 4; ++i) (&times[0][0][0])[i] = (int16_t)ship_asset_u16(packed + i * 2);
    static const int32_t calls[5][2] = {{-1, 1}, {-1, 0}, {0, 0}, {5, 0}, {7, 0}};
    for (unsigned i = 0; i < 5; ++i)
        ship_frontend_records_defaults(&player_profile, &game->record_color, names, times, calls[i][0], calls[i][1]);
}
