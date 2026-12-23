/* Portable host for one G machine: runs G on a thread over a Handoff, and
 * replays a recording the way the desktop window does for a solo G. */
#ifndef SHIP_WII_HOST_H
#define SHIP_WII_HOST_H

#include <stdbool.h>
#include <stdint.h>

#include "../../include/wipe/demo.h"
#include "../../include/wipe/link.h"

/* What the menus change in live play. */
typedef struct {
    LinkOriginal original;      /* only the present ones are given to G */
    uint32_t language;          /* 0 asks at the start; otherwise retail language index + 1 */
    bool music, skip_movies;
    LinkWiiOptions wii;
} HostOptions;

typedef struct {
    void *ctx;
    /* Starts entry(arg) on a thread with room for G; false if it cannot. */
    bool (*spawn)(void *ctx, void *(*entry)(void *), void *arg);
    void (*join)(void *ctx);
    /* True once the user asks to leave. */
    bool (*exit_requested)(void *ctx);
    /* Blocks until the next field. */
    void (*frame_wait)(void *ctx);
    /* One line of progress or log, ending in a newline. */
    void (*report)(void *ctx, const char *line);
    /* Optional. Phase NULL samples once per frame; a named phase marks a point in the run. */
    void (*memory)(void *ctx, const char *phase);
    /* Optional. Shows each field; rgb is NULL unless the field carries a picture. frame and menu stay
     * valid until the next field; menu holds frame->menu_glyphs rows to draw over the picture. */
    void (*present)(void *ctx, const LinkFrame *frame, const uint8_t *rgb, const LinkMenu *menu);
    /* G's picture stays in its VRAM for present to find, so it never crosses the link. */
    bool picture_in_place;
    /* Optional. Each race field's scene section (wipe/scene.h), valid during the call. Returns NULL or an error. */
    const char *(*scene)(void *ctx, const LinkFrame *frame, const uint8_t *section, size_t bytes);
    uint32_t scene_flags;       /* LINK_SCENE_* for those fields */
    /* Optional. Fills live input; not called during a replay. */
    void (*input)(void *ctx, const LinkFrame *last, LinkAsk *ask);
    /* Optional. Each reply's SPU mix with the movie sound: native s16 stereo at 44.1 kHz, `frames` frames, maybe 0. */
    void (*sound)(void *ctx, const int16_t *pcm, uint32_t frames);
    /* Optional. True to run the next field without its picture; present is not called for it then. */
    bool (*skip_picture)(void *ctx);
    /* Optional. G starts live play with these, and a change in the menus comes back here. Without them G shows
     * the retail Options pages, whose Audio and Video pages it cannot draw. */
    HostOptions *options;
    void (*options_changed)(void *ctx);
} HostPlatform;

/* Runs G over `demo` (NULL: no input). Returns NULL at the end, else the reason;
 * `*matched` is whether the replay passed (true without a demo). */
const char *host_run(const HostPlatform *platform, const char *assets, const Demo *demo, bool *matched);

#endif
