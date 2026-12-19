/* GX drawing for G's GPU. The EFB caches one VRAM rectangle ("win", the drawing area);
 * RAM VRAM is synced from it before anything reads RAM there, and refreshed into it after writes. */
#include "gpu_gx.h"

#ifdef WIIPOUT3_GX
#include <gccore.h>
#include <stdint.h>
#include <string.h>

#include "../../include/wipe/gpu.h"
#include "profile.h"

enum {
    EFB_W = 640,
    EFB_H = 528,
    POOL_BYTES = 12 << 20,
    TLUT_RING_BYTES = 128 << 10,
    WINDOWED_SLOTS = 8,
    PAGE_COUNT = 32,
    TLUT_SLOTS = 16,
};

/* The PS1 samples texel floor(u + 0.5) of the interpolated coordinate. */
#define UV_BIAS 0.5f

typedef struct {
    int x, y, w, h;
} Rect;

typedef struct {
    void *data;
    uint32_t sum;
    bool opaque, stp;
} PageTex;

typedef struct {
    PageTex tex;
    int depth, page, variant, keys;
} WindowTex;

enum { EFB_NONE, EFB_CLEAN, EFB_DIRTY };
enum { TEX_NONE, TEX_MODULATE, TEX_RAW };
/* CUTOUT drops texel colour 0; SOLID and BLEND split a semi-transparent texture by its STP bit. */
enum { PASS_OPAQUE, PASS_CUTOUT, PASS_SOLID, PASS_BLEND };

static uint16_t *vram;
static uint8_t *vram_hi;
static int colour_mode;
static bool ready, failed, owned, pending, staging_busy;
static uint8_t *pool_at, *pool_end;
static uint8_t *saved, *staging, *tlut_ring;
static size_t tlut_at;
static uint8_t expand[32];

/* A version per 64x256 VRAM block; caches keep the sum over the blocks they were built from. */
static uint32_t block_ver[32];

static Rect win;
static int efb = EFB_NONE;
static Rect saved_rect;
static uint32_t saved_sum;
static bool saved_valid;

static PageTex pages[3][PAGE_COUNT][2];
static WindowTex windowed[WINDOWED_SLOTS];
static int windowed_next;

static GXTexObj dither_tex;
static uint8_t dither_texels[64] __attribute__((aligned(32)));

static int pipe_key = -1;
static Rect scissor;
static const void *bound_data;
static int bound_slot = -1;
static int tlut_x = -1, tlut_y, tlut_entries, tlut_variant, tlut_slot, next_slot;
static uint32_t tlut_sum;
static bool tlut_opaque, tlut_stp;

void gpu_gx_vram(uint16_t *pixels, uint8_t *hi)
{
    vram = pixels;
    vram_hi = hi;
}

void gpu_gx_colour(int mode)
{
    colour_mode = mode;
}

static bool empty(Rect r)
{
    return r.w <= 0 || r.h <= 0;
}

static bool same(Rect a, Rect b)
{
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

static Rect cross(Rect a, Rect b)
{
    const int x0 = a.x > b.x ? a.x : b.x, y0 = a.y > b.y ? a.y : b.y;
    const int x1 = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
    const int y1 = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;
    return (Rect){x0, y0, x1 - x0, y1 - y0};
}

static bool contains(Rect outer, Rect inner)
{
    return !empty(outer) && inner.x >= outer.x && inner.y >= outer.y && inner.x + inner.w <= outer.x + outer.w &&
           inner.y + inner.h <= outer.y + outer.h;
}

/* EFB copies work on 2-pixel units; 4 also keeps the dither pattern's phase. */
static Rect align4(Rect r, Rect bound)
{
    const int x0 = r.x & ~3, y0 = r.y & ~3;
    const int x1 = (r.x + r.w + 3) & ~3, y1 = (r.y + r.h + 3) & ~3;
    return cross((Rect){x0, y0, x1 - x0, y1 - y0}, bound);
}

static Rect area_rect(const GxArea *a)
{
    return (Rect){a->x0, a->y0, a->x1 - a->x0 + 1, a->y1 - a->y0 + 1};
}

/* A rectangle that may wrap around VRAM, as up to four that do not. */
static int split(int x, int y, int w, int h, Rect out[4])
{
    x &= VRAM_W - 1;
    y &= VRAM_H - 1;
    if (w > VRAM_W) w = VRAM_W;
    if (h > VRAM_H) h = VRAM_H;
    if (w <= 0 || h <= 0) return 0;
    const int w0 = x + w > VRAM_W ? VRAM_W - x : w, h0 = y + h > VRAM_H ? VRAM_H - y : h;
    int n = 0;
    out[n++] = (Rect){x, y, w0, h0};
    if (w0 < w) out[n++] = (Rect){0, y, w - w0, h0};
    if (h0 < h) out[n++] = (Rect){x, 0, w0, h - h0};
    if (w0 < w && h0 < h) out[n++] = (Rect){0, 0, w - w0, h - h0};
    return n;
}

static void bump(Rect r)
{
    if (empty(r)) return;
    for (int by = r.y / 256; by <= (r.y + r.h - 1) / 256; by++)
        for (int bx = r.x / 64; bx <= (r.x + r.w - 1) / 64; bx++) block_ver[by * 16 + bx]++;
}

static uint32_t rect_sum(Rect r)
{
    uint32_t sum = 0;
    for (int by = r.y / 256; by <= (r.y + r.h - 1) / 256; by++)
        for (int bx = r.x / 64; bx <= (r.x + r.w - 1) / 64; bx++) sum += block_ver[by * 16 + bx];
    return sum;
}

/* Blocks across a row run that may wrap past VRAM's right edge. */
static uint32_t run_sum(int x, int y, int columns)
{
    uint32_t sum = 0;
    const int first = x / 64, last = (x + columns - 1) / 64;
    for (int bx = first; bx <= last; bx++) sum += block_ver[(y / 256) * 16 + (bx & 15)];
    return sum;
}

static void *take(size_t bytes)
{
    bytes = (bytes + 31) & ~(size_t)31;
    if ((size_t)(pool_end - pool_at) < bytes) return NULL;
    void *p = pool_at;
    pool_at += bytes;
    return p;
}

/* Waits for the GPU, after which buffers it read may be rewritten. */
static void drain(void)
{
    const ProfileSlot slot = profile_enter(PROFILE_GX_WAIT);
    GX_DrawDone();
    profile_enter(slot);
    pending = false;
    staging_busy = false;
}

static bool init(void)
{
    if (ready) return true;
    if (failed || !vram) return false;
    uint8_t *lo = (uint8_t *)(((uintptr_t)SYS_GetArena2Lo() + 31) & ~(uintptr_t)31);
    uint8_t *hi = SYS_GetArena2Hi();
    if (hi - lo < POOL_BYTES) {
        failed = true;
        SYS_Report("WIIPOUT3: GX GPU has no MEM2 pool, software raster\n");
        return false;
    }
    SYS_SetArena2Lo(lo + POOL_BYTES);
    pool_at = lo;
    pool_end = lo + POOL_BYTES;
    saved = take(EFB_W * EFB_H * 4);
    staging = take(EFB_W * EFB_H * 4);
    tlut_ring = take(TLUT_RING_BYTES);
    for (int v = 0; v < 32; v++) expand[v] = (uint8_t)((v * 527 + 23) >> 6);
    // The PS1's ordered dither plus 4, as I8 tiles of 8x4 texels; the TEV subtracts the 4 again.
    static const int8_t pattern[4][4] = {{-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) dither_texels[(y >> 2) * 32 + (y & 3) * 8 + x] = (uint8_t)(pattern[y & 3][x & 3] + 4);
    DCFlushRange(dither_texels, sizeof dither_texels);
    GX_InitTexObj(&dither_tex, dither_texels, 8, 8, GX_TF_I8, GX_REPEAT, GX_REPEAT, GX_FALSE);
    GX_InitTexObjLOD(&dither_tex, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    ready = true;
    SYS_Report("WIIPOUT3: GX GPU ready\n");
    return true;
}

/* G's GX state; the window sets its own each field, so G sets this again after gpu_gx_yield. */
static void claim(void)
{
    if (owned) return;
    owned = true;
    // The FIFO's high watermark suspends the GX thread; it must be the one writing, or the FIFO overflows.
    GX_SetCurrentGXThread();
    pipe_key = -1;
    scissor = (Rect){-1, -1, 0, 0};
    bound_data = NULL;
    GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
    GX_SetCopyFilter(GX_FALSE, NULL, GX_FALSE, NULL);
    GX_SetViewport(0, 0, EFB_W, EFB_H, 0, 1);
    Mtx44 projection;
    guOrtho(projection, 0, EFB_H, 0, EFB_W, 0, 1);
    GX_LoadProjectionMtx(projection, GX_ORTHOGRAPHIC);
    Mtx identity;
    guMtxIdentity(identity);
    GX_LoadPosMtxImm(identity, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);
    GX_SetCullMode(GX_CULL_NONE);
    GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    GX_SetColorUpdate(GX_TRUE);
    GX_SetAlphaUpdate(GX_FALSE);
    GX_SetDither(GX_FALSE);
    GX_SetLineWidth(6, GX_TO_ZERO);
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(2);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_TEX1, GX_IDENTITY);
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX1, GX_DIRECT);
    GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_POS, GX_POS_XY, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_TEX1, GX_TEX_ST, GX_F32, 0);
    // K0: the dither offset and blend mode 0's half; K1: mode 3's quarter and the STP alpha scale.
    GX_SetTevKColor(GX_KCOLOR0, (GXColor){4, 4, 4, 128});
    GX_SetTevKColor(GX_KCOLOR1, (GXColor){64, 64, 64, 224});
    GX_LoadTexObj(&dither_tex, GX_TEXMAP1);
}

static void set_scissor(Rect r)
{
    if (same(r, scissor)) return;
    scissor = r;
    GX_SetScissor(r.x - win.x, r.y - win.y, r.w, r.h);
}

static void pass_through(u8 stage)
{
    GX_SetTevAlphaIn(stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevAlphaOp(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

static void set_pipe(int tex, int pass, int blend, bool dither)
{
    const int key = tex | pass << 2 | blend << 4 | dither << 6;
    if (key == pipe_key) return;
    pipe_key = key;
    const bool blended = pass == PASS_BLEND;
    GX_SetTevOrder(GX_TEVSTAGE0, tex ? GX_TEXCOORD0 : GX_TEXCOORDNULL, tex ? GX_TEXMAP0 : GX_TEXMAP_NULL, GX_COLOR0A0);
    if (tex == TEX_MODULATE)
        GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_RASC, GX_CC_ZERO);
    else
        GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, tex ? GX_CC_TEXC : GX_CC_RASC);
    // The PS1 modulates by colour / 128.
    GX_SetTevColorOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, tex == TEX_MODULATE ? GX_CS_SCALE_2 : GX_CS_SCALE_1, GX_TRUE,
                     GX_TEVPREV);
    if (!tex) {
        GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_KONST);
        GX_SetTevKAlphaSel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    } else if (blended) {
        // STP texels have alpha 146 (RGB5A3 A3=4); times 224/255 is 127, the blend's half.
        GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_TEXA, GX_CA_KONST, GX_CA_ZERO);
        GX_SetTevKAlphaSel(GX_TEVSTAGE0, GX_TEV_KASEL_K1_A);
    } else {
        GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA);
    }
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    u8 stage = GX_TEVSTAGE1;
    if (dither) {
        GX_SetTevOrder(stage, GX_TEXCOORD1, GX_TEXMAP1, GX_COLORNULL);
        GX_SetTevColorIn(stage, GX_CC_TEXC, GX_CC_ZERO, GX_CC_ZERO, GX_CC_CPREV);
        GX_SetTevColorOp(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        pass_through(stage++);
        GX_SetTevOrder(stage, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
        GX_SetTevColorIn(stage, GX_CC_KONST, GX_CC_ZERO, GX_CC_ZERO, GX_CC_CPREV);
        GX_SetTevColorOp(stage, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        GX_SetTevKColorSel(stage, GX_TEV_KCSEL_K0);
        pass_through(stage++);
    }
    if (blended && blend == 3) {
        GX_SetTevOrder(stage, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLORNULL);
        GX_SetTevColorIn(stage, GX_CC_ZERO, GX_CC_CPREV, GX_CC_KONST, GX_CC_ZERO);
        GX_SetTevColorOp(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
        GX_SetTevKColorSel(stage, GX_TEV_KCSEL_K1);
        pass_through(stage++);
    }
    GX_SetNumTevStages(stage);
    if (pass == PASS_CUTOUT || (blended && tex))
        GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, blended ? GX_LESS : GX_ALWAYS, 200);
    else if (pass == PASS_SOLID)
        GX_SetAlphaCompare(GX_GREATER, 200, GX_AOP_AND, GX_ALWAYS, 0);
    else
        GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    if (!blended)
        GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    else if (blend == 0)
        GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    else if (blend == 2)
        GX_SetBlendMode(GX_BM_SUBTRACT, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
    else
        GX_SetBlendMode(GX_BM_BLEND, GX_BL_ONE, GX_BL_ONE, GX_LO_CLEAR);
}

/* One vertex in EFB pixels. TEX1 is the position / 8 on the 8x8 repeating dither map. */
static inline void vertex(float x, float y, uint8_t r, uint8_t g, uint8_t b, float s, float t)
{
    GX_Position2f32(x, y);
    GX_Color4u8(r, g, b, 255);
    GX_TexCoord2f32(s, t);
    GX_TexCoord2f32(x * (1.0f / 8), y * (1.0f / 8));
}

/* RAM VRAM to RGBA8 tiles, r.w x r.h texels. */
static void to_texture(uint8_t *out, Rect r)
{
    const ProfileSlot slot = profile_enter(PROFILE_GX_COPY);
    const int tiles = (r.w + 3) >> 2;
    for (int y = 0; y < r.h; y++) {
        const int line = (r.y + y) * VRAM_W + r.x;
        for (int x = 0; x < r.w; x++) {
            uint8_t *t = out + (((y >> 2) * tiles + (x >> 2)) << 6) + (((y & 3) << 2) + (x & 3)) * 2;
            const int i = line + x;
            t[0] = 0xFF;
            if (colour_mode == COLOUR_TRUE) {
                t[1] = vram_hi[i * 3];
                t[32] = vram_hi[i * 3 + 1];
                t[33] = vram_hi[i * 3 + 2];
            } else {
                const unsigned p = vram[i];
                t[1] = expand[p & 31];
                t[32] = expand[(p >> 5) & 31];
                t[33] = expand[(p >> 10) & 31];
            }
        }
    }
    DCFlushRange(out, (size_t)tiles * ((r.h + 3) >> 2) * 64);
    GX_InvalidateTexAll();
    profile_enter(slot);
}

static void draw_texture(void *data, Rect r)
{
    GXTexObj t;
    GX_InitTexObj(&t, data, r.w, r.h, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjLOD(&t, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GX_LoadTexObj(&t, GX_TEXMAP0);
    bound_data = NULL;
    set_pipe(TEX_RAW, PASS_OPAQUE, 0, false);
    set_scissor(r);
    const float x0 = r.x - win.x, y0 = r.y - win.y, x1 = x0 + r.w, y1 = y0 + r.h;
    GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, 4);
    vertex(x0, y0, 255, 255, 255, 0, 0);
    vertex(x1, y0, 255, 255, 255, 1, 0);
    vertex(x0, y1, 255, 255, 255, 0, 1);
    vertex(x1, y1, 255, 255, 255, 1, 1);
    GX_End();
    pending = true;
}

/* RAM pixels of r (inside win) into the EFB. */
static void put_rect(Rect r)
{
    claim();
    if (staging_busy) drain();
    to_texture(staging, r);
    draw_texture(staging, r);
    staging_busy = true;
}

static void load_win(void)
{
    claim();
    if (saved_valid && same(saved_rect, win) && saved_sum == rect_sum(win))
        draw_texture(saved, win);
    else
        put_rect(win);
    efb = EFB_CLEAN;
}

/* An EFB copy (RGBA8 tiles of r) to RAM. A pixel whose colour did not change keeps its mask bit. */
static void store_back(const uint8_t *in, Rect r)
{
    const ProfileSlot slot = profile_enter(PROFILE_GX_COPY);
    const int tiles = r.w >> 2;
    const bool true_colour = colour_mode == COLOUR_TRUE;
    for (int y = 0; y < r.h; y++) {
        const int line = (r.y + y) * VRAM_W + r.x;
        for (int x = 0; x < r.w; x++) {
            const uint8_t *t = in + (((y >> 2) * tiles + (x >> 2)) << 6) + (((y & 3) << 2) + (x & 3)) * 2;
            const int i = line + x;
            const uint16_t p = (uint16_t)((t[1] >> 3) | (t[32] >> 3) << 5 | (t[33] >> 3) << 10);
            if ((vram[i] & 0x7FFF) != p) vram[i] = p;
            if (true_colour) {
                vram_hi[i * 3] = t[1];
                vram_hi[i * 3 + 1] = t[32];
                vram_hi[i * 3 + 2] = t[33];
            }
        }
    }
    profile_enter(slot);
}

/* r must not wrap. Copying all of win also keeps the copy for reloading the EFB. */
static void sync_rect(Rect r)
{
    if (efb != EFB_DIRTY) return;
    Rect part = cross(r, win);
    if (empty(part)) return;
    part = align4(part, win);
    const bool full = same(part, win);
    uint8_t *buffer = full ? saved : staging;
    claim();
    GX_SetTexCopySrc(part.x - win.x, part.y - win.y, part.w, part.h);
    GX_SetTexCopyDst(part.w, part.h, GX_TF_RGBA8, GX_FALSE);
    GX_CopyTex(buffer, GX_FALSE);
    GX_PixModeSync();
    drain();
    DCInvalidateRange(buffer, (size_t)part.w * part.h * 4);
    GX_InvalidateTexAll();
    store_back(buffer, part);
    bump(part);
    if (full) {
        saved_rect = win;
        saved_sum = rect_sum(win);
        saved_valid = true;
        efb = EFB_CLEAN;
    }
}

/* The EFB holds nothing of the new win yet; the scissor is relative to win, so it is set again. */
static void move_win(Rect next)
{
    if (efb == EFB_DIRTY) sync_rect(win);
    win = next;
    efb = EFB_NONE;
    scissor = (Rect){-1, -1, 0, 0};
}

/* Makes win hold the area, loading the EFB from RAM if it holds something else. */
static bool use_area(Rect area)
{
    if (!contains(win, area)) {
        const Rect next = align4(area, (Rect){0, 0, VRAM_W, VRAM_H});
        if (next.w > EFB_W || next.h > EFB_H) return false;
        move_win(next);
    }
    claim();
    if (efb == EFB_NONE) load_win();
    return true;
}

static bool prepare(const GxArea *a)
{
    const Rect area = area_rect(a);
    if (a->mask_check || empty(area) || !init()) return false;
    if (!use_area(area)) return false;
    set_scissor(area);
    return true;
}

static uint16_t to_rgb5a3(unsigned p, bool semi)
{
    if (!p) return 0;
    const unsigned r = p & 31, g = (p >> 5) & 31, b = (p >> 10) & 31;
    if (semi && (p & 0x8000))
        return (uint16_t)(0x4000 | (r >> 1) << 8 | (g >> 1) << 4 | (b >> 1));
    return (uint16_t)(0x8000 | r << 10 | g << 5 | b);
}

/* One texture page as GX texels, through the texture window's u = (u & keep) | set. */
static void build_page(PageTex *t, int depth, int px, int py, int variant, const GxStyle *s)
{
    const int uk = s->u_keep, us = s->u_set, vk = s->v_keep, vs = s->v_set;
    const bool plain = uk == 0xFF && !us && vk == 0xFF && !vs;
    const ProfileSlot slot = profile_enter(PROFILE_GX_TEXTURE);
    uint8_t *out = t->data;
    t->opaque = t->stp = false;
    if (depth == 0) {
        // CI4: 8x8 tiles; GX puts the left texel in the high nibble, the PS1 in the low one.
        for (int ty = 0; ty < 32; ty++)
            for (int tx = 0; tx < 32; tx++)
                for (int r = 0; r < 8; r++) {
                    const int v = ((ty * 8 + r) & vk) | vs;
                    const uint16_t *row = vram + ((py + v) & (VRAM_H - 1)) * VRAM_W;
                    if (plain) {
                        const unsigned h0 = row[(px + tx * 2) & (VRAM_W - 1)], h1 = row[(px + tx * 2 + 1) & (VRAM_W - 1)];
                        *out++ = (uint8_t)((h0 & 15) << 4 | ((h0 >> 4) & 15));
                        *out++ = (uint8_t)(((h0 >> 8) & 15) << 4 | (h0 >> 12));
                        *out++ = (uint8_t)((h1 & 15) << 4 | ((h1 >> 4) & 15));
                        *out++ = (uint8_t)(((h1 >> 8) & 15) << 4 | (h1 >> 12));
                        continue;
                    }
                    for (int i = 0; i < 8; i += 2) {
                        const int u0 = ((tx * 8 + i) & uk) | us, u1 = ((tx * 8 + i + 1) & uk) | us;
                        const unsigned a = (row[(px + (u0 >> 2)) & (VRAM_W - 1)] >> ((u0 & 3) * 4)) & 15;
                        const unsigned b = (row[(px + (u1 >> 2)) & (VRAM_W - 1)] >> ((u1 & 3) * 4)) & 15;
                        *out++ = (uint8_t)(a << 4 | b);
                    }
                }
    } else if (depth == 1) {
        // CI8: 8x4 tiles.
        for (int ty = 0; ty < 64; ty++)
            for (int tx = 0; tx < 32; tx++)
                for (int r = 0; r < 4; r++) {
                    const int v = ((ty * 4 + r) & vk) | vs;
                    const uint16_t *row = vram + ((py + v) & (VRAM_H - 1)) * VRAM_W;
                    for (int i = 0; i < 8; i++) {
                        const int u = ((tx * 8 + i) & uk) | us;
                        *out++ = (uint8_t)(row[(px + (u >> 1)) & (VRAM_W - 1)] >> ((u & 1) * 8));
                    }
                }
    } else {
        // 15-bit: RGB5A3, 4x4 tiles.
        uint16_t *texel = (uint16_t *)out;
        for (int ty = 0; ty < 64; ty++)
            for (int tx = 0; tx < 64; tx++)
                for (int r = 0; r < 4; r++) {
                    const int v = ((ty * 4 + r) & vk) | vs;
                    const uint16_t *row = vram + ((py + v) & (VRAM_H - 1)) * VRAM_W;
                    for (int i = 0; i < 4; i++) {
                        const unsigned p = row[(px + (((tx * 4 + i) & uk) | us)) & (VRAM_W - 1)];
                        *texel++ = to_rgb5a3(p, variant);
                        if (p) {
                            if (p & 0x8000) t->stp = true;
                            else t->opaque = true;
                        }
                    }
                }
    }
    profile_enter(slot);
}

static const size_t page_bytes[3] = {256 * 256 / 2, 256 * 256, 256 * 256 * 2};

static PageTex *get_page(const GxStyle *s, bool semi)
{
    const int depth = s->depth > 2 ? 2 : s->depth;
    const int page = (s->page_x >> 6) | (s->page_y >> 8) << 4;
    const int variant = depth == 2 && semi;
    const int keys = s->u_keep | s->u_set << 8 | s->v_keep << 16 | s->v_set << 24;
    const uint32_t sum = run_sum(s->page_x, s->page_y, 64 << depth);
    PageTex *t;
    if (keys == (0xFF | 0xFF << 16)) {
        t = &pages[depth][page][variant];
    } else {
        WindowTex *w = NULL;
        for (int i = 0; i < WINDOWED_SLOTS && !w; i++) {
            WindowTex *c = &windowed[i];
            if (c->tex.data && c->depth == depth && c->page == page && c->variant == variant && c->keys == keys) w = c;
        }
        if (!w) {
            w = &windowed[windowed_next++ % WINDOWED_SLOTS];
            w->depth = depth;
            w->page = page;
            w->variant = variant;
            w->keys = keys;
            w->tex.sum = ~sum;
        }
        t = &w->tex;
    }
    if (t->data && t->sum == sum) return t;
    if (!t->data) {
        // Window slots change depth, so they get the largest size.
        t->data = take(t == &pages[depth][page][variant] ? page_bytes[depth] : page_bytes[2]);
        if (!t->data) return NULL;
    } else if (pending) {
        drain();
    }
    build_page(t, depth, s->page_x, s->page_y, variant, s);
    t->sum = sum;
    DCFlushRange(t->data, page_bytes[depth]);
    GX_InvalidateTexAll();
    bound_data = NULL;
    return t;
}

/* The CLUT as a TLUT in the next TMEM slot, unless the last one loaded is the same. */
static void load_tlut(int x, int y, int entries, bool semi)
{
    const uint32_t sum = run_sum(x, y, entries);
    if (x == tlut_x && y == tlut_y && entries == tlut_entries && semi == tlut_variant && sum == tlut_sum) return;
    const size_t bytes = (size_t)entries * 2;
    if (tlut_at + bytes > TLUT_RING_BYTES) {
        if (pending) drain();
        tlut_at = 0;
    }
    uint16_t *out = (uint16_t *)(tlut_ring + tlut_at);
    tlut_at += bytes;
    const uint16_t *row = vram + y * VRAM_W;
    tlut_opaque = tlut_stp = false;
    const ProfileSlot slot = profile_enter(PROFILE_GX_TEXTURE);
    for (int i = 0; i < entries; i++) {
        const unsigned p = row[(x + i) & (VRAM_W - 1)];
        out[i] = to_rgb5a3(p, semi);
        if (p) {
            if (p & 0x8000) tlut_stp = true;
            else tlut_opaque = true;
        }
    }
    profile_enter(slot);
    DCFlushRange(out, bytes);
    GXTlutObj tlut;
    GX_InitTlutObj(&tlut, out, GX_TL_RGB5A3, entries);
    tlut_slot = next_slot++ % TLUT_SLOTS;
    GX_LoadTlut(&tlut, GX_TLUT0 + tlut_slot);
    tlut_x = x;
    tlut_y = y;
    tlut_entries = entries;
    tlut_variant = semi;
    tlut_sum = sum;
}

static bool bind(const GxStyle *s, bool *opaque, bool *stp)
{
    const int depth = s->depth > 2 ? 2 : s->depth;
    // Pixels drawn into a texture page or CLUT reach RAM before the texture is built.
    if (efb == EFB_DIRTY) {
        gpu_gx_sync(s->page_x, s->page_y, 64 << depth, 256);
        if (depth < 2) gpu_gx_sync(s->clut_x, s->clut_y, depth ? 256 : 16, 1);
    }
    PageTex *t = get_page(s, s->semi);
    if (!t) return false;
    int slot = -1;
    if (depth < 2) {
        load_tlut(s->clut_x, s->clut_y, depth ? 256 : 16, s->semi);
        slot = tlut_slot;
        *opaque = tlut_opaque;
        *stp = tlut_stp;
    } else {
        *opaque = t->opaque;
        *stp = t->stp;
    }
    if (t->data != bound_data || slot != bound_slot) {
        GXTexObj obj;
        if (depth < 2)
            GX_InitTexObjCI(&obj, t->data, 256, 256, depth ? GX_TF_CI8 : GX_TF_CI4, GX_REPEAT, GX_REPEAT, GX_FALSE,
                            GX_TLUT0 + slot);
        else
            GX_InitTexObj(&obj, t->data, 256, 256, GX_TF_RGB5A3, GX_REPEAT, GX_REPEAT, GX_FALSE);
        GX_InitTexObjLOD(&obj, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
        GX_LoadTexObj(&obj, GX_TEXMAP0);
        bound_data = t->data;
        bound_slot = slot;
    }
    return true;
}

/* Vertices move half a pixel: the PS1 samples whole coordinates, GX samples pixel centres. */
static void emit(const GxVertex *v, int count, u8 primitive)
{
    profile_prim();
    GX_Begin(primitive, GX_VTXFMT1, count);
    for (int i = 0; i < count; i++)
        vertex(v[i].x - win.x + 0.5f, v[i].y - win.y + 0.5f, v[i].r, v[i].g, v[i].b,
               (v[i].u + UV_BIAS) * (1.0f / 256), (v[i].v + UV_BIAS) * (1.0f / 256));
    GX_End();
}

/* The passes for one primitive: semi-transparent textures draw their STP texels apart. */
static void draw(const GxVertex *v, int count, u8 primitive, const GxStyle *s, bool opaque, bool stp)
{
    const int tex = !s->textured ? TEX_NONE : s->raw ? TEX_RAW : TEX_MODULATE;
    if (!s->semi) {
        set_pipe(tex, tex ? PASS_CUTOUT : PASS_OPAQUE, 0, s->dither);
        emit(v, count, primitive);
    } else if (!tex) {
        set_pipe(TEX_NONE, PASS_BLEND, s->blend, s->dither);
        emit(v, count, primitive);
    } else {
        if (opaque) {
            set_pipe(tex, PASS_SOLID, 0, s->dither);
            emit(v, count, primitive);
        }
        if (stp) {
            set_pipe(tex, PASS_BLEND, s->blend, s->dither);
            emit(v, count, primitive);
        }
    }
    efb = EFB_DIRTY;
    pending = true;
}

bool gpu_gx_poly(const GxVertex *v, int count, const GxStyle *s, const GxArea *a)
{
    if (!prepare(a)) return false;
    bool opaque = true, stp = false;
    if (s->textured && !bind(s, &opaque, &stp)) return false;
    // A sync for a texture can change the scissor's base; set it again.
    set_scissor(area_rect(a));
    draw(v, count, count == 4 ? GX_TRIANGLESTRIP : GX_TRIANGLES, s, opaque, stp);
    return true;
}

bool gpu_gx_rect(const GxVertex *c, int w, int h, const GxStyle *s, const GxArea *a)
{
    if (!prepare(a)) return false;
    bool opaque = true, stp = false;
    if (s->textured && !bind(s, &opaque, &stp)) return false;
    set_scissor(area_rect(a));
    const GxVertex v[4] = {
        {c->x, c->y, c->u, c->v, c->r, c->g, c->b},
        {c->x + w, c->y, c->u + w, c->v, c->r, c->g, c->b},
        {c->x, c->y + h, c->u, c->v + h, c->r, c->g, c->b},
        {c->x + w, c->y + h, c->u + w, c->v + h, c->r, c->g, c->b},
    };
    draw(v, 4, GX_TRIANGLESTRIP, s, opaque, stp);
    return true;
}

bool gpu_gx_line(const GxVertex *v, bool semi, int blend, bool dither, const GxArea *a)
{
    if (!prepare(a)) return false;
    const GxStyle s = {.semi = semi, .blend = blend, .dither = dither};
    draw(v, 2, GX_LINES, &s, true, false);
    return true;
}

void gpu_gx_soft_begin(const GxArea *a)
{
    if (ready && efb == EFB_DIRTY && !empty(cross(area_rect(a), win))) sync_rect(win);
}

void gpu_gx_soft_end(const GxArea *a)
{
    if (!ready) return;
    const Rect area = cross(area_rect(a), (Rect){0, 0, VRAM_W, VRAM_H});
    bump(area);
    if (!empty(cross(area, win))) efb = EFB_NONE;
}

void gpu_gx_sync(int x, int y, int w, int h)
{
    if (!ready || efb != EFB_DIRTY) return;
    Rect parts[4];
    const int n = split(x, y, w, h, parts);
    for (int i = 0; i < n; i++) sync_rect(parts[i]);
}

void gpu_gx_written(int x, int y, int w, int h)
{
    if (!ready) return;
    Rect parts[4];
    const int n = split(x, y, w, h, parts);
    for (int i = 0; i < n; i++) {
        bump(parts[i]);
        const Rect part = cross(parts[i], win);
        if (efb != EFB_NONE && !empty(part)) put_rect(part);
    }
}

void gpu_gx_fill(int x, int y, int w, int h, int r, int g, int b, const GxArea *a)
{
    if (!init()) return;
    Rect parts[4];
    const int n = split(x, y, w, h, parts);
    for (int i = 0; i < n; i++) {
        bump(parts[i]);
        // A fill over the whole drawing area (the per-frame clear) moves win there without a load.
        const Rect area = align4(area_rect(a), (Rect){0, 0, VRAM_W, VRAM_H});
        if (!contains(win, area) && contains(parts[i], area) && area.w <= EFB_W && area.h <= EFB_H) move_win(area);
        const Rect part = cross(parts[i], win);
        if (empty(part) || (efb == EFB_NONE && !same(part, win))) continue;
        claim();
        set_pipe(TEX_NONE, PASS_OPAQUE, 0, false);
        set_scissor(part);
        const float x0 = part.x - win.x, y0 = part.y - win.y, x1 = x0 + part.w, y1 = y0 + part.h;
        GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, 4);
        vertex(x0, y0, r, g, b, 0, 0);
        vertex(x1, y0, r, g, b, 0, 0);
        vertex(x0, y1, r, g, b, 0, 0);
        vertex(x1, y1, r, g, b, 0, 0);
        GX_End();
        pending = true;
        // RAM has the fill too, so a fill over all of win leaves the two equal.
        if (efb == EFB_NONE) efb = EFB_CLEAN;
    }
}

void gpu_gx_yield(void)
{
    if (!ready) return;
    if (efb == EFB_DIRTY) sync_rect(win);
    efb = EFB_NONE;
    owned = false;
}

#endif
