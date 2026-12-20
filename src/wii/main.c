/* The Wii window: console, input, reset, and G on a libogc thread via the host core.
 * Plays <drive>:/apps/wiipout3/autoplay.dmo when present, else runs G with no input. */
#define _GNU_SOURCE
#include <fat.h>
#include <gccore.h>
#include <malloc.h>
#include <ogc/lwp_watchdog.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio_out.h"
#include "host.h"
#include "input.h"
#include "mem_report.h"
#include "profile.h"
#include "saves.h"
#ifdef WIIPOUT3_GX
#include "../../include/wipe/gpu.h"
#include "gpu_gx.h"
#include "scene_view.h"
#endif
#include "shots.h"
#include "video.h"

enum { G_STACK_BYTES = 256 << 10, G_PRIORITY = 64, LINE_BYTES = 512 };

typedef struct {
    const char *drive;
    const char *root;
} DataRoot;

static const DataRoot data_roots[] = {
    {"sd", "sd:/apps/wiipout3/assets"},
    {"usb", "usb:/apps/wiipout3/assets"},
};

typedef struct {
    void *stack;
    lwp_t thread;
} GameThreadState;

/* Set from interrupt context, so the callbacks only raise a flag. */
static volatile int reset_requested;
static volatile int power_requested;
static GameThreadState game_state;

static void on_reset(u32 irq, void *ctx)
{
    (void)irq;
    (void)ctx;
    reset_requested = 1;
}

static void on_power(void)
{
    power_requested = 1;
}

/* Scans input and handles power and reset. True when the user asks to leave. */
static bool exit_requested(void)
{
    input_scan();
    if (power_requested) {
        audio_stop();
        saves_flush();
        SYS_ResetSystem(SYS_POWEROFF, 0, 0);
    }
    if (input_home_pressed()) return true;
    return reset_requested != 0;
}

/* The error screens also take GameCube START; a running game does not. */
static void wait_for_exit(void)
{
    while (!exit_requested() && !input_start_pressed()) VIDEO_WaitVSync();
}

static const char *find_data_root(void)
{
    for (unsigned i = 0; i < sizeof data_roots / sizeof data_roots[0]; i++) {
        char manifest[128];
        snprintf(manifest, sizeof manifest, "%s/manifest.txt", data_roots[i].root);
        FILE *f = fopen(manifest, "rb");
        if (f) {
            fclose(f);
            return data_roots[i].root;
        }
    }
    return NULL;
}

/* stdout and stderr go to the console and, line by line, to the Dolphin log
 * (OSReport); debug builds also keep a file on the data drive. */
static FILE *console;
static bool console_on = true;
static FILE *log_file;
static char line[LINE_BYTES];
static size_t line_length;

static void report_line(void)
{
    line[line_length] = '\0';
    SYS_Report("%s\n", line);
    line_length = 0;
}

static ssize_t tee_write(void *cookie, const char *buf, size_t size)
{
    (void)cookie;
    if (console_on) fwrite(buf, 1, size, console);
    if (log_file) fwrite(buf, 1, size, log_file);
    for (size_t i = 0; i < size; i++) {
        if (buf[i] == '\n') {
            report_line();
        } else {
            if (line_length == sizeof line - 1) report_line();
            line[line_length++] = buf[i];
        }
    }
    return (ssize_t)size;
}

static void open_tee(const char *root)
{
    const cookie_io_functions_t functions = {NULL, tee_write, NULL, NULL};
    console = stdout;
#ifdef WIIPOUT3_DEBUG
    char path[128];
    snprintf(path, sizeof path, "%.*s:/apps/wiipout3/wiipout3.log", (int)strcspn(root, ":"), root);
    log_file = fopen(path, "w");
#else
    (void)root;
#endif
    FILE *tee = fopencookie(NULL, "w", functions);
    if (!tee) return;
    setvbuf(tee, NULL, _IONBF, 0);
    stdout = tee;
    stderr = tee;
}

static bool spawn(void *ctx, void *(*entry)(void *), void *arg)
{
    (void)ctx;
    game_state.stack = memalign(32, G_STACK_BYTES);
    if (!game_state.stack) return false;
    mem_paint_stack(game_state.stack, G_STACK_BYTES);
    if (LWP_CreateThread(&game_state.thread, entry, arg, game_state.stack, G_STACK_BYTES, G_PRIORITY)) {
        free(game_state.stack);
        game_state.stack = NULL;
        return false;
    }
    return true;
}

static void join(void *ctx)
{
    (void)ctx;
    LWP_JoinThread(game_state.thread, NULL);
    free(game_state.stack);
    game_state.stack = NULL;
}

static bool host_exit_requested(void *ctx)
{
    (void)ctx;
    return exit_requested();
}

enum { AUDIO_RATE = 44100, LATE_US = 50000, HALF_FIELD_US = 8333, FIELD_US = 20000, DROP_US = 4000, MOVIE_DROP_US = 25000, MAX_DROPS = 3 };

/* G's due time in ticks: each reply's SPU duration is added as it arrives. */
static uint64_t pace_due;
/* The game's own clock, counted in the sound it made, and the length of its last field. */
static uint64_t game_ns, field_ns;

static void host_sound(void *ctx, const int16_t *pcm, uint32_t frames)
{
    (void)ctx;
    audio_submit(pcm, frames);
    pace_due += microsecs_to_ticks((uint64_t)frames * 1000000 / AUDIO_RATE);
    field_ns = (uint64_t)frames * 1000000000 / AUDIO_RATE;
    game_ns += field_ns;
}

/* A vsync wait is idle time for the profiler; the caller's slot comes back after it. */
static void vsync_idle(void)
{
    const ProfileSlot slot = profile_enter(PROFILE_IDLE);
    VIDEO_WaitVSync();
    profile_enter(slot);
}

#ifdef WIIPOUT3_GX
/* Shots compare with G's own PAL pictures, so they get each scene as it is, not the race in between. */
#ifdef WIIPOUT3_SHOTS
static const bool in_between = false;
#else
static const bool in_between = true;
#endif
/* The last reply and its menu rows, while the race is drawn from its scenes. */
static const LinkFrame *scene_frame;
static const LinkMenu *scene_menu;
static bool steady;
static uint32_t pictures;
static uint64_t display_ns;

enum { NTSC_FIELD_NS = 16683333, CATCH_UP_FIELDS = 3, LEAD_PICTURES = 3 };

static const char *host_scene(void *ctx, const LinkFrame *frame, const uint8_t *section, size_t bytes)
{
    (void)ctx;
    const ProfileSlot slot = profile_enter(PROFILE_SCENE);
    const char *error = scene_view_read(section, bytes, in_between && !frame->pause_picture ? game_ns : 0);
    profile_enter(slot);
    return error;
}

static void draw_scene(uint64_t at_ns)
{
    int x, y;
    const ProfileSlot slot = profile_enter(PROFILE_VIEW);
    if (!scene_view_draw(at_ns, (int)scene_frame->width, (int)scene_frame->height, &x, &y)) abort();
    profile_enter(PROFILE_PRESENT);
    video_present(scene_frame, x, y, scene_menu);
    gpu_gx_select(GPU_GX_GAME);
    profile_enter(slot);
}

/* One picture for each vsync up to the next field of the game. The display's clock leads: the game and
 * the sound follow it, so the motion stays even, and the sound's own rate control takes up the rest. */
static void draw_between_fields(void)
{
    const uint64_t period = video_is_60hz() ? NTSC_FIELD_NS : field_ns, end = game_ns + field_ns;
    if (!steady) {
        steady = true;
        display_ns = game_ns;
        pictures = 0;
    }
    while (display_ns < end) {
        // A missed vsync is time that passed without a picture: the game catches up on it.
        const uint32_t lost = video_missed();
        profile_missed(lost);
        display_ns += period * (lost < CATCH_UP_FIELDS ? lost : CATCH_UP_FIELDS);
        if (display_ns >= end) break;
        draw_scene(display_ns);
        display_ns += period;
        // The first pictures fill the empty buffers, so the one before the race may stay a vsync longer.
        if (++pictures == LEAD_PICTURES) video_steady(true);
        profile_field(scene_frame);
    }
}

static void stop_steady(void)
{
    if (!steady) return;
    steady = false;
    video_steady(false);
    pace_due = gettime();
}
#endif

/* G runs a 20 ms PAL field; 60 Hz vsyncs are 16.7 ms, so on 60 Hz extra vsyncs fill the gap.
 * A late G gets no vsync wait, which would cost up to a field and starve the sound. */
static void wait_for_field(void)
{
    const uint64_t now = gettime();
    if (now > pace_due + microsecs_to_ticks(LATE_US)) pace_due = now;
    if (now >= pace_due) return;
    vsync_idle();
    if (video_is_60hz()) {
        while (pace_due > gettime() + microsecs_to_ticks(HALF_FIELD_US)) vsync_idle();
    } else {
        // 50 Hz vsyncs run a little faster than G's fields; this lead must not hide a later delay.
        const uint64_t limit = gettime() + microsecs_to_ticks(FIELD_US);
        if (pace_due > limit) pace_due = limit;
    }
}

/* The last reply; the host core keeps it until the next one. */
static const LinkFrame *last_frame;

static void host_frame_wait(void *ctx)
{
    (void)ctx;
    saves_tick();
#ifdef WIIPOUT3_GX
    if (scene_frame && in_between) {
        draw_between_fields();
        return;
    }
    stop_steady();
#endif
    wait_for_field();
    if (last_frame) profile_field(last_frame);
}

/* Profiles and shots need every field's picture, late or not. With GX a picture costs little. */
#if !defined(WIIPOUT3_GX) && !defined(WIIPOUT3_SHOTS) && !defined(WIIPOUT3_PROFILE)
#define SKIP_LATE_PICTURES
#endif

#ifdef SKIP_LATE_PICTURES
/* Whether the last picture was a movie's. A movie averages half a field of work, so it always catches up
 * and keeps its pictures through the field that the vsync wait can cost. */
static bool movie;

/* A late field drops its picture, not its sound. */
static bool host_skip_picture(void *ctx)
{
    (void)ctx;
    static int drops;
    const bool skip = gettime() > pace_due + microsecs_to_ticks(movie ? MOVIE_DROP_US : DROP_US) && drops < MAX_DROPS;
    drops = skip ? drops + 1 : 0;
    return skip;
}
#endif

#ifdef WIIPOUT3_SHOTS
enum { SHOT_HOLD_FIELDS = 600 };
static ShotList shots;

/* NAME@FRAME items that the Dolphin smoke writes to the SD card. */
static void load_shots(const char *root)
{
    char path[128], text[1024];
    snprintf(path, sizeof path, "%.*s:/apps/wiipout3/shots.txt", (int)strcspn(root, ":"), root);
    FILE *f = fopen(path, "rb");
    const size_t n = f ? fread(text, 1, sizeof text - 1, f) : 0;
    if (f) fclose(f);
    text[n] = '\0';
    if (!shots_parse(&shots, text)) SYS_Report("WIIPOUT3_SHOT list missing or bad\n");
}

#ifdef WIIPOUT3_GX
/* Dolphin's software Vulkan leaks several MB per race picture, so the pictures far from a shot are not drawn. */
static bool shot_is_near(uint32_t frame)
{
    enum { LEAD_FRAMES = 60 };
    return !shots_finished(&shots) && frame + LEAD_FRAMES >= shots.list[shots.next].frame;
}
#endif
#elif defined WIIPOUT3_GX
static bool shot_is_near(uint32_t frame) { (void)frame; return true; }
#endif

static void host_present(void *ctx, const LinkFrame *frame, const uint8_t *rgb, const LinkMenu *menu)
{
    (void)ctx;
    last_frame = frame;
#ifdef WIIPOUT3_GX
    (void)rgb;
    const bool race = frame->phase == PHASE_RACE && frame->scene_bytes && scene_view_ready();
    scene_frame = race ? frame : NULL;
    scene_menu = menu;
    if (race && !in_between) {
        if (shot_is_near(frame->frame)) draw_scene(0);
    } else if (!race) {
        int x, y, w, h;
        gpu_display_rect(&x, &y, &w, &h);
        const ProfileSlot slot = profile_enter(PROFILE_PRESENT);
        video_present(frame, x, y, menu);
        profile_enter(slot);
    }
#else
#ifdef SKIP_LATE_PICTURES
    movie = frame->rgb24;
    // A late field does not wait for a free frame buffer.
    if (video_queued() > 1) return;
#endif
    const ProfileSlot slot = profile_enter(PROFILE_PRESENT);
    video_present(frame, rgb, menu);
    profile_enter(slot);
#endif
#ifdef WIIPOUT3_SHOTS
    const Shot *shot = shots_due(&shots, frame->frame, true);
    if (!shot) return;
    SYS_Report("WIIPOUT3_SHOT %s frame %u %ux%u\n", shot->name, frame->frame, frame->width, frame->height);
    // The smoke copies a frame dump seconds after the report, so the shot stays on screen until then.
    for (int i = 0; i < SHOT_HOLD_FIELDS; i++) VIDEO_WaitVSync();
    if (shots_finished(&shots)) SYS_Report("WIIPOUT3_SHOT done\n");
#endif
}

static void host_input(void *ctx, const LinkFrame *last, LinkAsk *ask)
{
    (void)ctx;
    input_fill(last, ask);
}

static void host_options_changed(void *ctx)
{
    (void)ctx;
    saves_options_changed();
}

static void host_report(void *ctx, const char *text)
{
    (void)ctx;
    SYS_Report("%s", text);
}

static void host_memory(void *ctx, const char *phase)
{
    (void)ctx;
    if (phase) mem_report(phase);
    else mem_sample();
}

/* The recording is optional; a bad file is reported and the Wii waits. */
static Demo *load_autoplay(const char *root)
{
    char path[128];
    snprintf(path, sizeof path, "%.*s:/apps/wiipout3/autoplay.dmo", (int)strcspn(root, ":"), root);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fclose(f);
    char err[256];
    Demo *demo = demo_load(path, err, sizeof err);
    if (!demo) printf("Wiipout3: %s\n", err);
    return demo;
}

extern uint8_t __wii_mem2_start[], __wii_mem2_end[];

int main(void)
{
    memset(__wii_mem2_start, 0, (size_t)(__wii_mem2_end - __wii_mem2_start));
    // The loader's lowmem MEM2 bounds override the linker's __Arena2Lo, so move the arena past the statics.
    if ((uint8_t *)SYS_GetArena2Lo() < __wii_mem2_end) SYS_SetArena2Lo(__wii_mem2_end);
    video_init();
    input_init();
    SYS_SetResetCallback(on_reset);
    SYS_SetPowerCallback(on_power);
    printf("Wiipout3 starting\n");
    profile_watch_sd();
    fatInitDefault();

    const char *root = find_data_root();
    if (!root) {
        printf("Wiipout3: game data not found. Copy the assets folder made by the PC data tool to "
               "sd:/apps/wiipout3/assets/ (or usb:/apps/wiipout3/assets/). Press HOME to exit.\n");
        SYS_Report("WIIPOUT3: data missing\n");
        wait_for_exit();
        exit(0);
    }
    open_tee(root);
    printf("Data: %s\n", root);

    Demo *demo = load_autoplay(root);
#ifdef WIIPOUT3_SHOTS
    load_shots(root);
#endif
    /* A recording starts from its own state, so a replay gets no card and no settings. */
    if (!demo) {
        char drive[8];
        snprintf(drive, sizeof drive, "%.*s", (int)strcspn(root, ":"), root);
        saves_open(drive);
    }
    const HostPlatform platform = {NULL, spawn, join, host_exit_requested, host_frame_wait, host_report,
                                   host_memory, host_present,
#ifdef WIIPOUT3_GX
                                   .picture_in_place = true,
                                   .scene = host_scene,
                                   .scene_flags = in_between ? 0 : LINK_SCENE_CLASSIC_PAL,
#endif
                                   .input = host_input,
                                   .sound = host_sound,
#ifdef SKIP_LATE_PICTURES
                                   .skip_picture = host_skip_picture,
#endif
                                   .options = demo ? NULL : saves_options(),
                                   .options_changed = host_options_changed,
    };
    if (!video_start_gx()) {
        printf("Wiipout3: GX setup failed. Press HOME to exit.\n");
        wait_for_exit();
        exit(0);
    }
    if (!audio_start()) printf("Wiipout3: no sound, the game runs silent\n");
    console_on = false;
    bool matched = true;
    const char *error = host_run(&platform, root, demo, &matched);
    audio_stop();
    saves_flush();
    if (demo) printf("Wiipout3: replay %s\n", matched ? "matched" : "did not match");
    if (error) {
        console_on = true;
        video_show_error_console();
        printf("Wiipout3: %s. Press HOME to exit.\n", error);
        wait_for_exit();
    }
    demo_close(demo);
    exit(0);
}
