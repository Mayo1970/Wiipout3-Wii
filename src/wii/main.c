/* The Wii window: console, input, reset handling, and G on a libogc thread.
 * Each reply is read and discarded: the null renderer draws nothing. */
#define _GNU_SOURCE
#include <fat.h>
#include <gccore.h>
#include <malloc.h>
#include <ogc/pad.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wiiuse/wpad.h>
#include "../link_pipe.h"
#include "../../include/wipe/link.h"
#include "../../include/wipe/machine_g.h"

enum { G_STACK_BYTES = 256 << 10, G_PRIORITY = 64, REPORT_FRAMES = 60 };

typedef struct {
    const char *drive;
    const char *root;
} DataRoot;

static const DataRoot data_roots[] = {
    {"sd", "sd:/apps/wiipout3/assets"},
    {"usb", "usb:/apps/wiipout3/assets"},
};

typedef struct {
    LinkPipe *pipe;
    char *argv[6];
    int status;
} GameThread;

/* Set from interrupt context, so the callbacks only raise a flag. */
static volatile int reset_requested;
static volatile int power_requested;
static uint8_t scratch[4096];
static LinkAsk ask;
static LinkFrame frame;
static LinkRaceSetup race_setup;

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

static void video_console(void)
{
    VIDEO_Init();
    GXRModeObj *mode = VIDEO_GetPreferredMode(NULL);
    // The XFB must be uncached-addressable, hence K0 to K1.
    void *xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
    console_init(xfb, 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
    VIDEO_Configure(mode);
    VIDEO_SetNextFramebuffer(xfb);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    // Interlaced modes need a second field before the picture is stable.
    if (mode->viTVMode & VI_INTERLACE) {
        VIDEO_WaitVSync();
    }
}

/* Scans input and handles power and reset. True when the user asks to leave. */
static bool exit_requested(void)
{
    WPAD_ScanPads();
    PAD_ScanPads();
    if (power_requested) SYS_ResetSystem(SYS_POWEROFF, 0, 0);
    if (WPAD_ButtonsDown(0) & WPAD_BUTTON_HOME) return true;
    if (PAD_ButtonsDown(0) & PAD_BUTTON_START) return true;
    return reset_requested != 0;
}

static void wait_for_exit(void)
{
    while (!exit_requested()) VIDEO_WaitVSync();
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

#ifdef WIIPOUT3_DEBUG
/* Debug builds tee stdout and stderr to the data drive's log, next to the
 * console, so a run can be read back from the card. */
static FILE *console;
static FILE *log_file;

static ssize_t tee_write(void *cookie, const char *buf, size_t size)
{
    (void)cookie;
    fwrite(buf, 1, size, console);
    if (log_file) fwrite(buf, 1, size, log_file);
    return (ssize_t)size;
}

static void open_log(const char *root)
{
    const cookie_io_functions_t functions = {NULL, tee_write, NULL, NULL};
    char path[128];
    snprintf(path, sizeof path, "%.*s:/apps/wiipout3/wiipout3.log", (int)strcspn(root, ":"), root);
    log_file = fopen(path, "w");
    console = stdout;
    FILE *tee = fopencookie(NULL, "w", functions);
    if (!tee) return;
    setvbuf(tee, NULL, _IONBF, 0);
    stdout = tee;
    stderr = tee;
}
#endif

static bool thread_transfer(void *pipe, void *data, size_t bytes, bool writing)
{
    return link_pipe_transfer(pipe, true, data, bytes, writing);
}

static void *game_thread(void *arg)
{
    GameThread *game = arg;
    const MachineLink link = {game->pipe, thread_transfer};
    game->status = machine_g_main(6, game->argv, &link);
    link_pipe_close(game->pipe);
    return NULL;
}

static bool discard(LinkPipe *pipe, size_t bytes)
{
    while (bytes) {
        const size_t n = bytes < sizeof scratch ? bytes : sizeof scratch;
        if (!link_pipe_transfer(pipe, false, scratch, n, false)) return false;
        bytes -= n;
    }
    return true;
}

/* Reads one reply in the order the desktop window does (main.c receive). */
static const char *receive_reply(LinkPipe *pipe)
{
    const char *io_error = "the machine went away";
    if (!link_pipe_transfer(pipe, false, &frame, sizeof frame, false)) return io_error;
    if (frame.width > LINK_MAX_W || frame.height > LINK_MAX_H || frame.picture > LINK_PICTURE_NONE)
        return "bad reply";
    if (frame.picture == LINK_PICTURE_RGB && !discard(pipe, (size_t)frame.width * frame.height * 3))
        return io_error;
    const uint32_t audio[3] = {frame.spu_frames, frame.cd_frames, frame.xa_frames};
    for (unsigned s = 0; s < 3; s++) {
        if (audio[s] > LINK_MAX_AUDIO || !discard(pipe, (size_t)audio[s] * 4)) return "bad sound";
    }
    if (frame.semantic_bytes > LINK_MAX_SEMANTIC || !discard(pipe, frame.semantic_bytes)) return "bad semantic";
    if (frame.spu_writes > LINK_MAX_SPU_WRITES ||
        !discard(pipe, (size_t)frame.spu_writes * sizeof(LinkSpuWrite)))
        return "bad SPU writes";
    if (frame.spu_state_bytes > LINK_MAX_SPU_STATE || !discard(pipe, frame.spu_state_bytes)) return "bad SPU state";
    if (frame.scene_bytes > LINK_MAX_SCENE || !discard(pipe, frame.scene_bytes)) return "bad scene";
    if (frame.video == LINK_VIDEO_NEW) {
        const uint32_t pitch = frame.video_pitch;
        if (!frame.rgb24 || !frame.width || !frame.height || pitch < frame.width * 3 || pitch > LINK_MAX_W * 3)
            return "bad video";
        if (!discard(pipe, (size_t)pitch * frame.height)) return io_error;
    } else if (frame.video_pitch || (frame.video != LINK_VIDEO_NONE && frame.video != LINK_VIDEO_HELD)) {
        return "bad video";
    }
    if (!frame.ok) return frame.detail;
    if (frame.menu_glyphs > LINK_MENU_GLYPHS) return "bad menu";
    if ((frame.menu_glyphs || frame.menu_view) &&
        !discard(pipe, link_menu_bytes(frame.menu_glyphs, frame.menu_view)))
        return io_error;
    if ((frame.game_flags & LINK_GAME_PLAY_RECORDING) && !discard(pipe, LINK_RECORDING_NAME)) return io_error;
    if (!frame.race_setup) return NULL;
    if (!link_pipe_transfer(pipe, false, &race_setup, sizeof race_setup, false)) return io_error;
    if (race_setup.ghost_bytes > LINK_TRIAL_MAX_BYTES || !discard(pipe, race_setup.ghost_bytes)) return "bad ghost";
    return NULL;
}

/* Runs frames until the user leaves (NULL) or the machine stops (the reason). */
static const char *run_frames(LinkPipe *pipe)
{
    char hello;
    if (!link_pipe_transfer(pipe, false, &hello, 1, false) || hello != LINK_GAME_HELLO) return "G did not start";
    SYS_Report("WIIPOUT3: G started\n");
    uint32_t next_report = 0;
    for (;;) {
        if (exit_requested()) return NULL;
        memset(&ask, 0, sizeof ask);
        ask.scene_picture = LINK_PICTURE_NONE;
        if (!link_pipe_transfer(pipe, false, &ask, sizeof ask, true)) return "the machine went away";
        const char *error = receive_reply(pipe);
        if (error) return error;
        if (frame.frame >= next_report) {
            SYS_Report("WIIPOUT3: G frame %u\n", frame.frame);
            next_report = frame.frame - frame.frame % REPORT_FRAMES + REPORT_FRAMES;
        }
        VIDEO_WaitVSync();
    }
}

static void run_game(const char *root)
{
    LinkPipe *pipe = link_pipe_create();
    void *stack = memalign(32, G_STACK_BYTES);
    if (!pipe || !stack) {
        printf("Wiipout3: out of memory for G.\n");
        SYS_Report("WIIPOUT3: G not started\n");
        link_pipe_destroy(pipe);
        free(stack);
        wait_for_exit();
        return;
    }
    GameThread game = {.pipe = pipe, .argv = {"wiipout3", (char *)root, "0", "g", "none", "off"}};
    lwp_t thread;
    if (LWP_CreateThread(&thread, game_thread, &game, stack, G_STACK_BYTES, G_PRIORITY)) {
        printf("Wiipout3: cannot start G.\n");
        SYS_Report("WIIPOUT3: G not started\n");
        link_pipe_destroy(pipe);
        free(stack);
        wait_for_exit();
        return;
    }
    const char *error = run_frames(pipe);
    link_pipe_close(pipe);
    LWP_JoinThread(thread, NULL);
    if (game.status) printf("G exited with status %d.\n", game.status);
    if (error) {
        printf("Wiipout3: %s. Press HOME to exit.\n", error);
        SYS_Report("WIIPOUT3: G stopped: %s\n", error);
        wait_for_exit();
    }
    link_pipe_destroy(pipe);
    free(stack);
}

extern uint8_t __wii_mem2_start[], __wii_mem2_end[];

int main(void)
{
    memset(__wii_mem2_start, 0, (size_t)(__wii_mem2_end - __wii_mem2_start));
    video_console();
    WPAD_Init();
    PAD_Init();
    SYS_SetResetCallback(on_reset);
    SYS_SetPowerCallback(on_power);
    printf("Wiipout3 starting\n");
    fatInitDefault();

    const char *root = find_data_root();
    if (!root) {
        printf("Wiipout3: game data not found. Copy the assets folder made by the PC data tool to "
               "sd:/apps/wiipout3/assets/ (or usb:/apps/wiipout3/assets/). Press HOME to exit.\n");
        SYS_Report("WIIPOUT3: data missing\n");
        wait_for_exit();
        exit(0);
    }
#ifdef WIIPOUT3_DEBUG
    open_log(root);
#endif
    printf("Data: %s\n", root);
    run_game(root);
    exit(0);
}
