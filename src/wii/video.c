/* GX output for the Wii window: each field's picture is a texture, fitted to the VI mode and console
 * aspect, copied into one of three XFBs. The VI interrupt shows them in turn, so nobody waits for GX. */
#include "video.h"
#ifdef WIIPOUT3_GX
#include "../../include/wipe/gpu.h"
#include "gpu_gx.h"
#endif
#include "mem2.h"
#include "menu_text.h"
#include "profile.h"

#include <gccore.h>
#include <malloc.h>
#include <ogc/machine/processor.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { FIFO_BYTES = 256 << 10, TEX_MAX_W = 1024, TEX_MAX_H = 512, XFBS = 3 };

/* The black border on each side, in percent, for what a TV hides behind its edge. 5 still cut UT99Wii's
 * picture on a CRT and 10 was too much. 0 also turns filtering off, for pixel checks. */
#ifndef WII_SAFE_AREA
#define WII_SAFE_AREA 7
#endif
/* libogc's modes show the XFB on 640 of the line's 720 pixels, which is too narrow; 4:3 is about 704. */
enum { VI_LINE = 720, VI_WIDTH = 704 };

static GXRModeObj mode;
static void *xfb[XFBS];
/* Frame n is in xfb[n % XFBS]; the console's frame 0 counts as shown. finished follows GX's draw tokens. */
static volatile uint32_t submitted, shown;
static volatile uint16_t finished;
static volatile bool steady;
static volatile uint32_t missed;
static void *fifo;
/* Two copies: GX can still read the last picture while the CPU writes the next one. */
static uint16_t *texels[2];
static int texel_copy;

typedef struct {
    void *data;
    uint32_t format, tex_w, tex_h;
    float x, y, w, h;
} Picture;
static Picture picture;
static bool widescreen;

static void window_state(void);

static void clear_xfb(void *buffer)
{
    VIDEO_ClearFrameBuffer(&mode, buffer, COLOR_BLACK);
    const int x = (mode.fbWidth * WII_SAFE_AREA / 100) & ~1, y = mode.xfbHeight * WII_SAFE_AREA / 100;
    console_init(buffer, x, y, mode.fbWidth - 2 * x, mode.xfbHeight - 2 * y, mode.fbWidth * VI_DISPLAY_PIX_SZ);
}

/* The VI mode and console aspect, for the Dolphin log and hardware reports. */
static void report_mode(void)
{
    static const char *const standards[] = {"NTSC", "PAL", "MPAL", "DEBUG", "DEBUG PAL", "EURGB60"};
    const uint32_t standard = mode.viTVMode >> 2, scan = mode.viTVMode & 3;
    SYS_Report("WIIPOUT3: video %s %u%s %s, efb %ux%u xfb %u vi %ux%u at %u,%u\n",
               standard < 6 ? standards[standard] : "?", mode.viHeight,
               scan == VI_PROGRESSIVE ? "p" : scan == VI_NON_INTERLACE ? "ds" : "i", widescreen ? "16:9" : "4:3",
               mode.fbWidth, mode.efbHeight, mode.xfbHeight, mode.viWidth, mode.viHeight, mode.viXOrigin,
               mode.viYOrigin);
}

void video_init(void)
{
    VIDEO_Init();
    mode = *VIDEO_GetPreferredMode(NULL);
    mode.viWidth = VI_WIDTH;
    mode.viXOrigin = (VI_LINE - VI_WIDTH) / 2;
    widescreen = CONF_GetAspectRatio() == CONF_ASPECT_16_9;
    // The XFB must be uncached-addressable, hence K0 to K1.
    for (int i = XFBS - 1; i >= 0; i--) {
        xfb[i] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(&mode));
        clear_xfb(xfb[i]);
    }
    VIDEO_Configure(&mode);
    VIDEO_SetNextFramebuffer(xfb[0]);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    // As in libogc's template: non-interlaced modes wait one more field before drawing.
    if (mode.viTVMode & VI_NON_INTERLACE) VIDEO_WaitVSync();
    report_mode();
}

static void drawn(u16 token)
{
    finished = token;
}

/* Before the VI takes its registers, so a finished frame is on screen from this very field. */
static void retrace(u32 count)
{
    (void)count;
    if (shown != submitted && (int16_t)(finished - (uint16_t)(shown + 1)) >= 0) {
        shown++;
        VIDEO_SetNextFramebuffer(xfb[shown % XFBS]);
        VIDEO_Flush();
    } else if (steady) {
        missed++;
    }
}

bool video_start_gx(void)
{
    fifo = memalign(32, FIFO_BYTES);
    for (int i = 0; i < 2; i++) texels[i] = mem2_malloc(TEX_MAX_W * TEX_MAX_H * 2);
    if (!fifo || !texels[0] || !texels[1] || !menu_text_init()) return false;
    memset(fifo, 0, FIFO_BYTES);
    GX_Init(fifo, FIFO_BYTES);
    const uint32_t w = mode.fbWidth, h = mode.efbHeight;
    const uint32_t lines = GX_SetDispCopyYScale(GX_GetYScaleFactor(h, mode.xfbHeight));
    GX_SetDispCopySrc(0, 0, w, h);
    GX_SetDispCopyDst(w, lines);
    GX_SetFieldMode(mode.field_rendering, mode.viHeight == 2 * mode.xfbHeight);
    GX_SetDispCopyGamma(GX_GM_1_0);
    GX_SetCopyClear((GXColor){0, 0, 0, 255}, GX_MAX_Z24);
    window_state();
    // Clears the EFB, so the first field has no stale pixels to copy.
    GX_CopyDisp(xfb[1], GX_TRUE);
    GX_DrawDone();
    GX_SetDrawSyncCallback(drawn);
    VIDEO_SetPreRetraceCallback(retrace);
    return true;
}

/* The window's GX state. G's GPU path sets its own, so this is set again for every field. */
static void window_state(void)
{
    const uint32_t w = mode.fbWidth, h = mode.efbHeight;
    GX_SetViewport(0, 0, w, h, 0, 1);
    GX_SetScissor(0, 0, w, h);
    GX_SetCopyFilter(mode.aa, mode.sample_pattern, GX_TRUE, mode.vfilter);
    GX_SetPixelFmt(mode.aa ? GX_PF_RGBA6_Z24 : GX_PF_RGB8_Z24, GX_ZC_LINEAR);
    GX_SetCullMode(GX_CULL_NONE);
    GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    GX_SetColorUpdate(GX_TRUE);
    GX_SetNumChans(0);
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GX_SetNumTevStages(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLORNULL);
    GX_SetTevOp(GX_TEVSTAGE0, GX_REPLACE);
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XY, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
    Mtx identity;
    Mtx44 projection;
    guMtxIdentity(identity);
    GX_LoadPosMtxImm(identity, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);
    // Top of the EFB maps to the top of the screen, so picture rows are not flipped.
    guOrtho(projection, 0, h, 0, w, 0, 1);
    GX_LoadProjectionMtx(projection, GX_ORTHOGRAPHIC);
}

#ifdef WIIPOUT3_GX
/* A picture that GX did not draw (movies, loading screens), from G's VRAM to 4x4 tiles. */
static void convert_vram(uint16_t *out, const uint16_t *vram, uint32_t left, uint32_t top, bool rgb24)
{
    for (uint32_t ty = 0; ty < picture.tex_h; ty += 4)
        for (uint32_t tx = 0; tx < picture.tex_w; tx += 4)
            for (uint32_t y = ty; y < ty + 4; y++) {
                const uint16_t *row = vram + ((top + y) & (VRAM_H - 1)) * VRAM_W;
                for (uint32_t x = tx; x < tx + 4; x++) {
                    if (x >= picture.w || y >= picture.h) {
                        *out++ = rgb24 ? 0 : 0x8000;
                    } else if (rgb24) {
                        // The triples are PS1 little-endian bytes across host-order halfwords.
                        const uint32_t at = x * 3, i = left + at / 2;
                        const unsigned a = row[i & (VRAM_W - 1)], b = row[(i + 1) & (VRAM_W - 1)];
                        const uint32_t rgb = at & 1 ? a >> 8 | b << 8 : a | (b & 255) << 16;
                        *out++ = (uint16_t)((rgb & 0xF8) << 8 | (rgb >> 5 & 0x7E0) | (rgb >> 19 & 31));
                    } else {
                        const unsigned p = row[(left + x) & (VRAM_W - 1)];
                        *out++ = (uint16_t)(0x8000 | (p & 31) << 10 | (p & 0x3E0) | ((p >> 10) & 31));
                    }
                }
            }
}
#else
/* RGB24 rows to 4x4 RGB565 tiles, the layout GX reads; padding texels stay black. */
static void convert_picture(uint16_t *out, const uint8_t *rgb, uint32_t pic_w, uint32_t pic_h)
{
    for (uint32_t ty = 0; ty < picture.tex_h; ty += 4) {
        for (uint32_t tx = 0; tx < picture.tex_w; tx += 4) {
            for (uint32_t y = 0; y < 4; y++) {
                for (uint32_t x = 0; x < 4; x++) {
                    const uint32_t px = tx + x, py = ty + y;
                    uint16_t texel = 0;
                    if (px < pic_w && py < pic_h) {
                        const uint8_t *p = rgb + (py * pic_w + px) * 3;
                        texel = (uint16_t)(((p[0] >> 3) << 11) | ((p[1] >> 2) << 5) | (p[2] >> 3));
                    }
                    *out++ = texel;
                }
            }
        }
    }
}
#endif

/* The next texel buffer, as the source of a new CPU-written picture. GX is done with it: it last
 * served a frame before the newest one, and video_present waits until those are on screen. */
static uint16_t *next_texels(uint32_t w, uint32_t h, uint32_t format)
{
    texel_copy ^= 1;
    picture = (Picture){texels[texel_copy], format, (w + 3) & ~3u, (h + 3) & ~3u, 0, 0, w, h};
    return texels[texel_copy];
}

static void flush_texels(void)
{
    DCFlushRange(picture.data, picture.tex_w * picture.tex_h * 2);
    GX_InvalidateTexAll();
}

#ifdef WIIPOUT3_GX
/* G's GPU draws into the EFB between fields, so the border around the picture is cleared to black. */
static void clear_efb(void)
{
    const float w = mode.fbWidth, h = mode.efbHeight;
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO);
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    GX_Position2f32(0, 0);
    GX_TexCoord2f32(0, 0);
    GX_Position2f32(w, 0);
    GX_TexCoord2f32(0, 0);
    GX_Position2f32(w, h);
    GX_TexCoord2f32(0, 0);
    GX_Position2f32(0, h);
    GX_TexCoord2f32(0, 0);
    GX_End();
    GX_SetTevOp(GX_TEVSTAGE0, GX_REPLACE);
}
#endif

typedef struct {
    float x, y, w, h;
} Area;

/* Where the picture goes in the EFB. */
static Area picture_area(void)
{
    const float w = mode.fbWidth, h = mode.efbHeight, safe = 1 - 2 * WII_SAFE_AREA / 100.0f;
    // A 16:9 TV stretches the XFB, so the 4:3 picture is pillarboxed to keep its shape.
    const float pw = safe * (widescreen ? w * 3 / 4 : w);
    // The PS1 shows a picture's field lines 1:1, so a 256-line PAL picture never fills more than 256 of 288 lines.
    const float field_lines = picture.h > 288 ? picture.h / 2 : picture.h;
    const float fill = 2.0f * field_lines / mode.viHeight;
    const float ph = h * (fill < safe ? fill : safe);
    return (Area){(w - pw) / 2, (h - ph) / 2, pw, ph};
}

static void draw_picture(const Area *at)
{
    // Between two sizes this close, nearest sampling would double some texels and not others.
    const bool smooth = WII_SAFE_AREA != 0;
    const u8 filter = smooth ? GX_LINEAR : GX_NEAR;
    GXTexObj texture;
    GX_InitTexObj(&texture, picture.data, picture.tex_w, picture.tex_h, picture.format, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjLOD(&texture, filter, filter, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GX_LoadTexObj(&texture, GX_TEXMAP0);
    const float x0 = at->x, y0 = at->y, x1 = x0 + at->w, y1 = y0 + at->h;
    // The filter must not take in the texels next to the picture.
    const float edge = smooth ? 0.5f : 0;
    const float s0 = (picture.x + edge) / picture.tex_w, s1 = (picture.x + picture.w - edge) / picture.tex_w;
    const float t0 = (picture.y + edge) / picture.tex_h, t1 = (picture.y + picture.h - edge) / picture.tex_h;
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    GX_Position2f32(x0, y0);
    GX_TexCoord2f32(s0, t0);
    GX_Position2f32(x1, y0);
    GX_TexCoord2f32(s1, t0);
    GX_Position2f32(x1, y1);
    GX_TexCoord2f32(s1, t1);
    GX_Position2f32(x0, y1);
    GX_TexCoord2f32(s0, t1);
    GX_End();
}

bool video_is_60hz(void)
{
    const uint32_t standard = mode.viTVMode >> 2;
    return standard != VI_PAL && standard != VI_DEBUG_PAL;
}

uint32_t video_queued(void)
{
    return submitted - shown;
}

void video_steady(bool on)
{
    missed = 0;
    steady = on;
}

uint32_t video_missed(void)
{
    u32 level;
    _CPU_ISR_Disable(level);
    const uint32_t count = missed;
    missed = 0;
    _CPU_ISR_Restore(level);
    return count;
}

/* Draws the picture into the next XFB and leaves the rest to GX and the retrace interrupt. */
static void submit(const LinkFrame *frame, const LinkMenu *menu)
{
#ifdef WIIPOUT3_GX
    gpu_gx_yield();
    window_state();
    clear_efb();
#else
    window_state();
#endif
    if (picture.data) {
        const Area at = picture_area();
        draw_picture(&at);
        menu_text_draw(frame, menu, at.x, at.y, at.w, at.h);
    }
    GX_CopyDisp(xfb[(submitted + 1) % XFBS], GX_TRUE);
    GX_SetDrawSync((u16)(submitted + 1));
    GX_Flush();
    submitted++;
}

static void wait_for_xfb(void)
{
    const ProfileSlot slot = profile_enter(PROFILE_IDLE);
    while (video_queued() >= XFBS - 1) VIDEO_WaitVSync();
    profile_enter(slot);
}

#ifdef WIIPOUT3_GX
/* Halfwords only, so two of them compare with memcmp. */
typedef struct {
    int16_t x, y, w, h, rgb24;
} Rect16;

void video_present(const LinkFrame *frame, int x, int y, const LinkMenu *menu)
{
    static uint32_t version;
    static Rect16 last;
    wait_for_xfb();
    gpu_gx_take();
    const Rect16 rect = {(int16_t)x, (int16_t)y, (int16_t)frame->width, (int16_t)frame->height, frame->rgb24 != 0};
    GxPicture drawn_page;
    if (!rect.w || !rect.h) {
        // Nothing to show yet: the last picture stays.
    } else if (!rect.rgb24 && gpu_gx_picture(x, y, rect.w, rect.h, &drawn_page)) {
        picture = (Picture){drawn_page.data, GX_TF_RGB5A3, drawn_page.tex_w, drawn_page.tex_h,
                            drawn_page.x, drawn_page.y, rect.w, rect.h};
        last = (Rect16){0};
    } else {
        const int span = rect.rgb24 ? (rect.w * 3 + 1) / 2 : rect.w;
        const uint32_t now = gpu_gx_version(x, y, span, rect.h);
        if (now != version || memcmp(&rect, &last, sizeof rect)) {
            const ProfileSlot slot = profile_enter(PROFILE_PICTURE);
            uint16_t *out = next_texels(rect.w, rect.h, rect.rgb24 ? GX_TF_RGB565 : GX_TF_RGB5A3);
            convert_vram(out, gpu_gx_pixels(x, y, span, rect.h), (uint32_t)x, (uint32_t)y, rect.rgb24);
            flush_texels();
            profile_enter(slot);
            version = now;
            last = rect;
        }
    }
    submit(frame, menu);
}
#else
void video_present(const LinkFrame *frame, const uint8_t *rgb, const LinkMenu *menu)
{
    wait_for_xfb();
    if (rgb && frame->width && frame->height) {
        const ProfileSlot slot = profile_enter(PROFILE_PICTURE);
        convert_picture(next_texels(frame->width, frame->height, GX_TF_RGB565), rgb, frame->width, frame->height);
        flush_texels();
        profile_enter(slot);
    }
    submit(frame, menu);
}
#endif

void video_show_error_console(void)
{
    while (video_queued()) VIDEO_WaitVSync();
    clear_xfb(xfb[shown % XFBS]);
}
