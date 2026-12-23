/* The host core shared by the Wii and the POSIX replay tool. The solo-G
 * replay follows src/main.c for one G: no E, dev, recording or presentation. */
#include "host.h"
#include "handoff.h"
#include "movie_sound.h"
#include "profile.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../include/wipe/dev.h"
#include "../../include/wipe/gpu.h"
#include "../../include/wipe/link.h"
#include "../../include/wipe/machine_g.h"
#include "../../include/wipe/scene.h"

#ifdef __wii__
/* newlib on libogc declares no setenv, but links one. */
int setenv(const char *name, const char *value, int overwrite);
#endif

enum { REPORT_FRAMES = 600, MENU_SETTLE = 20, RACE_MARK_FRAMES = 1200 };

typedef struct {
    Handoff *pipe;
    char *argv[6];
    int status;
} GameThread;

typedef struct {
    const HostPlatform *platform;
    Handoff *pipe;
    const Demo *demo;
    uint32_t demo_checks;
    DemoCursor cursor;
    DemoPart part;
    int settle;                 /* -1 until the first menu; then frames left until the menu part */
    bool entered;               /* race demo: G reached the line */
    LinkPhase sent_phase;       /* where G was when the last ask's pad was read */
    uint32_t race_k, line_frame, starts, start_clock;
    uint32_t race_frame;       /* the first race's start frame */
    bool race_mark_reported;
    uint32_t delayed_pad, delayed_unplug;
    LinkControllers delayed_controllers;
    uint32_t checks_seen, checks_menu, checks_bad;
    bool menu_reported;
    uint32_t next_report;
    LinkFrame last;
    uint8_t *picture;           /* the RGB scanout of the last reply, for checks */
} Session;

static bool game_transfer(void *context, void *data, size_t bytes, bool writing)
{
    return handoff_transfer(context, true, data, bytes, writing);
}

static void *game_thread(void *arg)
{
    GameThread *game = arg;
    const MachineLink link = {game->pipe, game_transfer};
    game->status = machine_g_main(6, game->argv, &link);
    handoff_close(game->pipe);
    return NULL;
}

static void memory_mark(Session *s, const char *phase)
{
    if (s->platform->memory) s->platform->memory(s->platform->ctx, phase);
}

static void say(Session *s, const char *format, ...)
{
    char line[512];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof line, format, args);
    va_end(args);
    s->platform->report(s->platform->ctx, line);
}

static bool io(Session *s, void *data, size_t bytes, bool writing)
{
    return handoff_transfer(s->pipe, false, data, bytes, writing);
}

static bool discard(Session *s, size_t bytes)
{
    return io(s, NULL, bytes, false);
}

/* The scene section where G built it: the field, which also stands right before its records. */
static const char *receive_scene(Session *s, const LinkFrame *frame)
{
    const size_t records = frame->scene_bytes - sizeof(SceneField);
    const uint8_t *section = handoff_borrow(s->pipe, sizeof(SceneField));
    if (section && records) {
        section = handoff_borrow(s->pipe, records);
        if (section) section -= sizeof(SceneField);
    }
    return section ? s->platform->scene(s->platform->ctx, frame, section, frame->scene_bytes) : "bad scene";
}

/* The menu part, with main.c's checks: present indexes its tables with these values. */
static const char *receive_menu(Session *s, const LinkFrame *frame, LinkMenu *menu)
{
    if (frame->menu_glyphs > LINK_MENU_GLYPHS) return "bad menu";
    if (!frame->menu_glyphs && !frame->menu_view) return NULL;
    if (!io(s, menu, link_menu_bytes(frame->menu_glyphs, frame->menu_view), false)) return "the machine went away";
    for (unsigned i = 0; i < frame->menu_glyphs; i++) {
        const LinkMenuGlyph *g = &menu->glyphs[i];
        if (!g->w || !g->h || g->shape >= LINK_MENU_SHAPES || g->style >= LINK_MENU_STYLES ||
            !menu->shapes[g->shape].width || menu->shapes[g->shape].width > 32)
            return "bad menu";
    }
    return NULL;
}

/* Reads one reply in the order main.c's receive does. The SPU mix and movie sound go to the sound
 * callback when set. */
static const char *receive_reply(Session *s, LinkFrame *frame, LinkMenu *menu)
{
    const char *io_error = "the machine went away";
    if (!io(s, frame, sizeof *frame, false)) return io_error;
    if (frame->width > LINK_MAX_W || frame->height > LINK_MAX_H || frame->picture > LINK_PICTURE_NONE)
        return "bad reply";
    if (frame->picture == LINK_PICTURE_RGB) {
        const size_t bytes = (size_t)frame->width * frame->height * 3;
        if (s->picture ? !io(s, s->picture, bytes, false) : !discard(s, bytes)) return io_error;
    }
    static int16_t spu_pcm[LINK_MAX_AUDIO * 2], xa_pcm[LINK_MAX_AUDIO * 2];
    const uint32_t audio[3] = {frame->spu_frames, frame->cd_frames, frame->xa_frames};
    for (unsigned n = 0; n < 3; n++) {
        if (audio[n] > LINK_MAX_AUDIO) return "bad sound";
        if (n != 1 && s->platform->sound) {
            if (audio[n] && !io(s, n ? xa_pcm : spu_pcm, (size_t)audio[n] * 4, false)) return "bad sound";
        } else if (!discard(s, (size_t)audio[n] * 4)) {
            return "bad sound";
        }
    }
    if (s->platform->sound) {
        const ProfileSlot link_slot = profile_enter(PROFILE_SOUND_OUT);
        movie_sound_put(xa_pcm, frame->xa_frames, frame->xa_serial);
        movie_sound_mix(spu_pcm, frame->spu_frames, frame->xa_rate);
        s->platform->sound(s->platform->ctx, spu_pcm, frame->spu_frames);
        profile_enter(link_slot);
    }
    if (frame->semantic_bytes > LINK_MAX_SEMANTIC || !discard(s, frame->semantic_bytes)) return "bad semantic";
    if (frame->spu_writes > LINK_MAX_SPU_WRITES ||
        !discard(s, (size_t)frame->spu_writes * sizeof(LinkSpuWrite)))
        return "bad SPU writes";
    if (frame->spu_state_bytes > LINK_MAX_SPU_STATE || !discard(s, frame->spu_state_bytes)) return "bad SPU state";
    if (frame->scene_bytes > LINK_MAX_SCENE) return "bad scene";
    if (s->platform->scene && frame->ok && frame->scene_bytes > sizeof(SceneField)) {
        const char *error = receive_scene(s, frame);
        if (error) return error;
    } else if (!discard(s, frame->scene_bytes)) {
        return "bad scene";
    }
    if (frame->video == LINK_VIDEO_NEW) {
        const uint32_t pitch = frame->video_pitch;
        if (!frame->rgb24 || !frame->width || !frame->height || pitch < frame->width * 3 || pitch > LINK_MAX_W * 3)
            return "bad video";
        if (!discard(s, (size_t)pitch * frame->height)) return io_error;
    } else if (frame->video_pitch || (frame->video != LINK_VIDEO_NONE && frame->video != LINK_VIDEO_HELD)) {
        return "bad video";
    }
    if (!frame->ok) return frame->detail;
    const char *menu_error = receive_menu(s, frame, menu);
    if (menu_error) return menu_error;
    if ((frame->game_flags & LINK_GAME_PLAY_RECORDING) && !discard(s, LINK_RECORDING_NAME)) return io_error;
    if (!frame->race_setup) return NULL;
    static LinkRaceSetup race_setup;
    if (!io(s, &race_setup, sizeof race_setup, false)) return io_error;
    if (race_setup.ghost_bytes > LINK_TRIAL_MAX_BYTES || !discard(s, race_setup.ghost_bytes)) return "bad ghost";
    return NULL;
}

/* The recording's word, one field late after the boot part (as main.c does),
 * and nothing before a race demo's line. */
static void choose_input(Session *s, uint32_t *pad, LinkControllers *devices, uint32_t *dev_bits)
{
    *pad = 0;
    *devices = (LinkControllers){0};
    const bool race_demo = demo_race_setup(s->demo) != NULL;
    if (!(race_demo && !s->entered) && s->settle <= 0) {
        *pad = demo_pad(s->demo, &s->cursor, s->sent_phase, s->last.screen);
        *devices = s->cursor.controllers;
    }
    *dev_bits = race_demo || s->part == DEMO_RACE ? s->cursor.dev : 0;
    if (s->part == DEMO_BOOT) return;
    const uint32_t pad_now = *pad;
    const LinkControllers devices_now = *devices;
    const uint32_t unplug_now = *dev_bits & DEV_UNPLUG_MASK;
    *pad = s->delayed_pad;
    *devices = s->delayed_controllers;
    *dev_bits = (*dev_bits & ~DEV_UNPLUG_MASK) | s->delayed_unplug;
    if (!s->last.race_tick) {
        s->delayed_pad = pad_now;
        s->delayed_controllers = devices_now;
        s->delayed_unplug = unplug_now;
    }
}

/* Whether the next field may need its picture for a check; field() can advance race_k by one first. */
static bool checkpoint_due(const Session *s)
{
    uint64_t hash;
    return s->demo_checks && s->part == DEMO_RACE &&
           (demo_check(s->demo, &s->cursor, s->race_k, &hash) || demo_check(s->demo, &s->cursor, s->race_k + 1, &hash));
}

/* The desktop's live menus, without the rows for a window, a renderer choice or input mappings. */
static void live_settings(const HostOptions *options, LinkAsk *ask)
{
    ask->original = options->original;
    ask->original.present |= LINK_ORIGINAL_KEEP;
    ask->wii = options->wii;
    ask->wii.present = 1;
    ask->settings = (LinkSettings){
        .flags = LINK_SETTINGS_ENABLED | LINK_SETTINGS_CATEGORIES | LINK_SETTINGS_VIDEO_V2 | LINK_SETTINGS_MOVIE_OPTION |
                 LINK_SETTINGS_NAME_EDITOR | LINK_SETTINGS_GAME_MENU | LINK_SETTINGS_MENU_BACK |
                 (options->language << LINK_SETTINGS_LANGUAGE_SHIFT) |
                 (options->music ? LINK_SETTINGS_MUSIC : 0) | (options->skip_movies ? LINK_SETTINGS_SKIP_MOVIES : 0),
        .dither = COLOUR_DITHER,
        /* Stock trial controls, as desktop live play asks: a saved ghost is marked for them. */
        .input_devices = LINK_INPUT_FIXED_DISPLAY | LINK_INPUT_RETAIL_TRIAL,
    };
}

/* Takes the changes that a reply carries; true when there is one. */
static bool take_options(HostOptions *options, const LinkFrame *frame)
{
    const bool original = (frame->original.present & LINK_ORIGINAL_ALL) != 0;
    const uint32_t flags = frame->settings.flags;
    if (original) options->original = frame->original;
    if (flags & LINK_SETTINGS_ENABLED) {
        options->language = (flags & LINK_SETTINGS_LANGUAGE_MASK) >> LINK_SETTINGS_LANGUAGE_SHIFT;
        options->music = (flags & LINK_SETTINGS_MUSIC) != 0;
        options->skip_movies = (flags & LINK_SETTINGS_SKIP_MOVIES) != 0;
    }
    if (frame->wii.present) options->wii = frame->wii;
    return original || (flags & LINK_SETTINGS_ENABLED) || frame->wii.present;
}

/* One ask and its reply. A recording's ask carries its input and the start
 * words of its races; the picture is kept for the checkpoint hash. */
static const char *exchange(Session *s)
{
    const Demo *d = s->demo;
    const bool skip = s->platform->skip_picture && !checkpoint_due(s) && s->platform->skip_picture(s->platform->ctx);
    const bool present = s->platform->present != NULL && !skip;
    const bool copy = !s->platform->picture_in_place && !skip && (d || present);
    LinkAsk ask = {.scene_picture = copy ? LINK_PICTURE_RGB : LINK_PICTURE_NONE};
    /* Scenes only around a race: they would only cost time in the menus and movies. */
    if (s->platform->scene && (s->last.phase == PHASE_RACE || s->last.phase == PHASE_LINE)) {
        ask.scene_distance = SCENE_DRAW_CLASSIC;
        ask.scene_flags = s->platform->scene_flags;
    }
    LinkPhase phase = (LinkPhase)s->last.phase;
    if (phase == PHASE_RACE && s->part == DEMO_RACE && s->last.frame == s->line_frame) phase = PHASE_ELSEWHERE;
    s->sent_phase = phase;
    const bool race_demo = d && demo_race_setup(d) != NULL;
    if (d) {
        choose_input(s, &ask.pad, &ask.controllers, &ask.dev);
        if (race_demo) ask.settings = s->cursor.settings;
        ask.original = demo_original(d);
        ask.menu_tap = s->cursor.menu_tap;
        memcpy(ask.text, s->cursor.text, sizeof ask.text);
        if (s->cursor.resume) ask.resume = *s->cursor.resume;
        ask.start = demo_race_start(d, s->starts);
        ask.late = demo_race_late(d, s->starts);
        ask.begun = demo_race_begun(d, s->starts);
        ask.early = demo_race_early(d, s->starts);
        ask.early_restart = demo_restart_early(d, s->last.restarts + 1);
        ask.second = demo_race_second(d, s->starts);
        ask.second_restart = demo_restart_second(d, s->last.restarts + 1);
        if (s->demo_checks) ask.scene_flags |= LINK_SCENE_RETAIN_PICTURE;
        if (race_demo) ask.race_demo = s->entered ? LINK_RACE_BLIND : s->last.ok ? 0 : LINK_RACE_ENTER;
#ifdef WIIPOUT3_PROFILE
        ask.scene_flags |= LINK_SCENE_PROFILE; /* G installs its phase hooks only when this is set */
#endif
    }
    if (!d && s->platform->options) live_settings(s->platform->options, &ask);
    if (!d && s->platform->input) s->platform->input(s->platform->ctx, &s->last, &ask);
    profile_enter(PROFILE_LINK);
    if (!io(s, &ask, sizeof ask, true)) return "the machine went away";
    if (race_demo && (ask.race_demo & LINK_RACE_ENTER)) {
        const LinkRaceSetup *setup = demo_race_setup(d);
        if (!io(s, (void *)setup, sizeof *setup, true) ||
            !io(s, (void *)demo_race_ghost(d), setup->ghost_bytes, true))
            return "the machine went away";
    }
    /* Static: a stopped machine's reason (frame.detail) outlives this call. */
    static LinkFrame frame;
    static LinkMenu menu;
    const char *error = receive_reply(s, &frame, &menu);
    profile_enter(PROFILE_HOST);
    if (error) return error;
    if (present) s->platform->present(s->platform->ctx, &frame, frame.picture == LINK_PICTURE_RGB ? s->picture : NULL, &menu);
    if (!d && s->platform->options && take_options(s->platform->options, &frame))
        s->platform->options_changed(s->platform->ctx);
    s->last = frame;
    return NULL;
}

/* The picture checks and race-frame counting for one reply, as main.c does
 * them after the reply is read. */
static const char *check_field(Session *s)
{
    uint64_t want;
    if (s->demo_checks && s->part == DEMO_RACE && s->sent_phase == PHASE_RACE &&
        demo_check(s->demo, &s->cursor, s->race_k, &want)) {
        if (s->last.halt) {
            s->checks_menu++;
        } else {
            s->checks_seen++;
            if (s->last.picture != LINK_PICTURE_RGB || !s->picture) return "no picture to check";
            const uint64_t hash = link_picture_hash(s->picture, (size_t)s->last.width * s->last.height * 3);
            if (want != hash && !s->checks_bad++)
                say(s, "[G] demo: does not match the recording at race frame %u (frame %u)\n", s->race_k, s->last.frame);
        }
    }
    return NULL;
}

/* Part changes, as main.c does them: menu settling, the line and the menu. */
static void change_part(Session *s)
{
    if (demo_race_setup(s->demo)) return;
    const LinkPhase next = (LinkPhase)s->last.phase;
    bool to_race = next == PHASE_RACE && s->part != DEMO_RACE;
    bool to_menu = next == PHASE_MENU && s->part == DEMO_RACE;
    if (!to_race && !to_menu && s->part == DEMO_BOOT) {
        if (s->settle > 0) to_menu = --s->settle == 0;
        else if (s->settle < 0 && next == PHASE_MENU) s->settle = MENU_SETTLE;
    }
    if (!to_race && !to_menu) return;
    s->part = to_race ? DEMO_RACE : DEMO_MENU;
    s->race_k = 0;
    if (to_race) s->line_frame = s->last.frame;
    demo_enter(s->demo, &s->cursor, s->part);
}

/* Progress lines and memory marks for a reply, shared by replays and live play. */
static void report_progress(Session *s)
{
    if (s->last.starts != s->starts) {
        say(s, "WIIPOUT3: race started at frame %u\n", s->last.frame);
        if (!s->starts) s->race_frame = s->last.frame;
        s->starts++;
        memory_mark(s, "race");
    }
    if (s->starts && !s->race_mark_reported && s->last.frame >= s->race_frame + RACE_MARK_FRAMES) {
        s->race_mark_reported = true;
        memory_mark(s, "race+1200");
    }
    if (!s->menu_reported && s->last.phase == PHASE_MENU) {
        say(s, "WIIPOUT3: menu at frame %u\n", s->last.frame);
        s->menu_reported = true;
        memory_mark(s, "menu");
    }
    if (s->last.frame >= s->next_report) {
        say(s, "WIIPOUT3: G frame %u\n", s->last.frame);
        s->next_report = s->last.frame + REPORT_FRAMES;
    }
}

static const char *field(Session *s)
{
    const char *error = exchange(s);
    if (error) return error;
    report_progress(s);
    if (demo_race_setup(s->demo) && s->last.phase == PHASE_LINE) s->entered = true;
    if (s->part == DEMO_RACE) {
        if (s->race_k == 0) s->start_clock = s->last.race_clock;
        if (s->race_k == 1 && s->last.race_clock != s->start_clock) {
            s->race_k = 2;
            if (!demo_skip(s->demo, &s->cursor))
                say(s, "[G] demo: the recording changes input on the race frame skipped\n");
        }
    }
    error = check_field(s);
    if (error) return error;
    if (s->part == DEMO_RACE && s->last.phase == PHASE_RACE && !s->last.race_tick) s->race_k++;
    change_part(s);
    return NULL;
}

/* The summary lines main.c prints for a solo G, and whether the replay passed. */
static bool summarise(Session *s)
{
    const uint32_t reached = s->checks_seen + s->checks_menu;
    const bool over = demo_over(s->demo, &s->cursor);
    if (reached != s->demo_checks || !over)
        say(s, "[G] demo: incomplete playback -- %u of %u checkpoints reached, %u mismatching\n",
            reached, s->demo_checks, s->checks_bad);
    else if (!s->demo_checks)
        say(s, "[G] demo: completed input playback (no picture checkpoints recorded)\n");
    else if (!s->checks_seen)
        say(s, "[G] demo: verified nothing -- no checkpoint was reached\n");
    else if (!s->checks_bad)
        say(s, "[G] demo: %u checkpoints, all matching the recording (%u under a race menu)\n",
            s->checks_seen, s->checks_menu);
    else
        say(s, "[G] demo: %u of %u checkpoints do not match the recording (%u under a race menu)\n",
            s->checks_bad, s->checks_seen, s->checks_menu);
    return (!s->demo_checks || s->checks_seen) && reached == s->demo_checks && over && !s->checks_bad;
}

static const char *run_frames(Session *s)
{
    char hello;
    if (!io(s, &hello, 1, false) || hello != LINK_GAME_HELLO) return "G did not start";
    say(s, "WIIPOUT3: G started\n");
    memory_mark(s, "start");
    for (;;) {
        if (s->platform->exit_requested(s->platform->ctx)) return NULL;
        const char *error;
        if (s->demo) {
            error = field(s);
        } else {
            error = exchange(s);
            if (!error) report_progress(s);
        }
        if (error) return error;
        memory_mark(s, NULL);
        if (s->demo && demo_over(s->demo, &s->cursor)) return NULL;
        if (!s->demo && (s->last.game_flags & LINK_GAME_EXIT)) return NULL;
        s->platform->frame_wait(s->platform->ctx);
    }
}

const char *host_run(const HostPlatform *platform, const char *assets, const Demo *demo, bool *matched)
{
    Session s = {0};
    s.platform = platform;
    s.demo = demo;
    s.settle = -1;
    s.part = DEMO_BOOT;
    *matched = true;
    s.picture = (demo || platform->present) && !platform->picture_in_place ? malloc((size_t)LINK_MAX_W * LINK_MAX_H * 3) : NULL;
    if (demo) {
        if (demo_session(demo) >= 0 && !demo_race_setup(demo)) {
            say(&s, "WIIPOUT3: native recordings are not replayed here\n");
            *matched = false;
            return "native recording";
        }
        // The checkpoints hash the software rasteriser's pixels, so GX pictures cannot match them.
        s.demo_checks = platform->picture_in_place ? 0 : demo_check_count(demo);
        if (demo_race_setup(demo)) s.cursor.settings = demo_settings(demo);
    }
    setenv("SHIP3OUT_PADS", demo && demo_pads(demo) == 1 ? "1" : "2", 1);

    s.pipe = handoff_create();
    if (!s.pipe) {
        say(&s, "WIIPOUT3: G not started\n");
        return "cannot create the link";
    }
    /* The Classic preset's colour mode, as the desktop passes it: recordings hash dithered pictures. */
    char dither[4];
    snprintf(dither, sizeof dither, "%d", (int)COLOUR_DITHER);
    GameThread game = {.pipe = s.pipe, .argv = {"wiipout3", (char *)assets, dither, "g", "none", "on"}};
    if (!platform->spawn(platform->ctx, game_thread, &game)) {
        say(&s, "WIIPOUT3: G not started\n");
        handoff_destroy(s.pipe);
        return "cannot start G";
    }
    const char *error = run_frames(&s);
    if (error) say(&s, "WIIPOUT3: G stopped: %s\n", error);
    handoff_close(s.pipe);
    /* Before join: the G stack is freed there, and mem_report reads it. */
    memory_mark(&s, "end");
    platform->join(platform->ctx);
    if (game.status) say(&s, "[G] exited with status %d\n", game.status);
    handoff_destroy(s.pipe);
    if (demo) {
        *matched = !error && summarise(&s);
        say(&s, "WIIPOUT3: replay done\n");
    }
    free(s.picture);
    return error;
}
