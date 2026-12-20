/* GX drawing for the PS1 GPU. The EFB caches one VRAM rectangle ("win", the drawing area or page). A finished
 * win goes to a "held" texture copy, which the window shows; RAM VRAM gets those pixels only when read. */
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
    HELD_COUNT = 2,
    // TMEM above the texture cache: 512-byte slots for 16-entry CLUTs, 8 KB slots for 256-entry ones.
    TLUT_TMEM = 0xC0000,
    TLUT_SETS = 96,
    TLUT_WAYS = 2,
    TLUT_SMALL = TLUT_SETS * TLUT_WAYS,
    TLUT_LARGE = 4,
};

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

/* A copy of one win as RGB5A3 tiles, cut to 15 bits as VRAM is. RAM lacks its pixels while it is stale. */
typedef struct {
    Rect rect;
    uint8_t *data;
    uint32_t sum, age;
    bool valid, stale;
} Held;

typedef struct {
    int x, y, context;
    uint32_t sum, serial;
    bool semi, used, opaque, stp;
} Tlut;

/* One VRAM and the caches built from it: G's own, and the one that Classic draws G's scenes into. */
typedef struct {
    uint16_t *vram;
    // A version per 64x256 VRAM block; caches keep the sum over the blocks they were built from.
    uint32_t block_ver[32];
    Rect win;
    // The display page, when known: split-screen views then share one win.
    Rect page;
    int efb;
    Held held[HELD_COUNT];
    PageTex pages[3][PAGE_COUNT][2];
    WindowTex windowed[WINDOWED_SLOTS];
    int windowed_next;
} Context;

enum { EFB_NONE, EFB_CLEAN, EFB_DIRTY };
enum { TEX_NONE, TEX_MODULATE, TEX_RAW };
/* CUTOUT drops texel colour 0; SOLID and BLEND split a semi-transparent texture by its STP bit. */
enum { PASS_OPAQUE, PASS_CUTOUT, PASS_SOLID, PASS_BLEND };

static Context contexts[GPU_GX_CONTEXTS], *cx = contexts;
static bool ready, failed, owned, pending, staging_busy;
static lwp_t owner = LWP_THREAD_NULL;
static uint8_t *pool_at, *pool_end;
static uint8_t *staging, *tlut_ring;
static size_t tlut_at;
static uint32_t ages;

static GXTexObj dither_tex;
static uint8_t dither_texels[64] __attribute__((aligned(32)));

static int pipe_key = -1;
static Rect scissor;
static const void *bound_data;
static int bound_slot = -1;
/* Whether the bound texture is a held copy: it has no alpha, so its black texels are found by colour. */
static bool screen;
/* The area of the last prepare, while nothing changed the EFB, the scissor or the thread since. */
static bool armed;
static GxArea armed_area;
/* Goes up when any cached texture can be out of date. */
static uint32_t epoch = 1;

/* Recent styles and the textures they bind, so that a primitive need not check every block version. */
typedef struct {
    uint32_t page, window, clut, epoch, serial;
    void *data;
    int16_t slot;
    bool opaque, stp;
} Bound;
enum { BOUND_COUNT = 128 };
static Bound bounds[BOUND_COUNT];
static Tlut tluts[TLUT_SMALL + TLUT_LARGE];
static uint8_t tlut_next[TLUT_SETS], tlut_large_next;
static GXTlutRegion tlut_regions[TLUT_SMALL + TLUT_LARGE];

void gpu_gx_vram(int context, uint16_t *pixels)
{
    contexts[context].vram = pixels;
}

void gpu_gx_colour(int mode)
{
    // The held copies have 15 bits, so the 24-bit display shadow needs the software path.
    if (mode == COLOUR_TRUE) failed = true;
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

void gpu_gx_page(int context, int x, int y, int w, int h)
{
    contexts[context].page = align4((Rect){x, y, w, h}, (Rect){0, 0, VRAM_W, VRAM_H});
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
    epoch++;
    for (int by = r.y / 256; by <= (r.y + r.h - 1) / 256; by++)
        for (int bx = r.x / 64; bx <= (r.x + r.w - 1) / 64; bx++) cx->block_ver[by * 16 + bx]++;
}

static uint32_t rect_sum(Rect r)
{
    uint32_t sum = 0;
    for (int by = r.y / 256; by <= (r.y + r.h - 1) / 256; by++)
        for (int bx = r.x / 64; bx <= (r.x + r.w - 1) / 64; bx++) sum += cx->block_ver[by * 16 + bx];
    return sum;
}

/* Blocks across a row run that may wrap past VRAM's right edge. */
static uint32_t run_sum(int x, int y, int columns)
{
    uint32_t sum = 0;
    const int first = x / 64, last = (x + columns - 1) / 64;
    for (int bx = first; bx <= last; bx++) sum += cx->block_ver[(y / 256) * 16 + (bx & 15)];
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

static GXTlutRegion *tlut_region(u32 name)
{
    return &tlut_regions[name];
}

static bool init(void)
{
    if (ready) return true;
    if (failed || !cx->vram) return false;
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
    for (int c = 0; c < GPU_GX_CONTEXTS; c++)
        for (int i = 0; i < HELD_COUNT; i++) contexts[c].held[i].data = take(EFB_W * EFB_H * 2);
    staging = take(EFB_W * EFB_H * 2);
    tlut_ring = take(TLUT_RING_BYTES);
    for (int i = 0; i < TLUT_SMALL + TLUT_LARGE; i++)
        GX_InitTlutRegion(&tlut_regions[i], TLUT_TMEM + (i < TLUT_SMALL ? i * 512 : TLUT_SMALL * 512 + (i - TLUT_SMALL) * 8192),
                          i < TLUT_SMALL ? GX_TLUT_16 : GX_TLUT_256);
    GX_SetTlutRegionCallback(tlut_region);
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

void gpu_gx_take(void)
{
    const lwp_t self = LWP_GetSelf();
    if (owner == self) return;
    // The last thread's watermark suspend must end (FIFO empty) before this one takes GX,
    // or the resume goes to this thread and the last one never runs.
    if (owner != LWP_THREAD_NULL) drain();
    GX_SetCurrentGXThread();
    owner = self;
}

/* The VRAM path's GX state; the window sets its own each field, so this is set again after gpu_gx_yield. */
static void claim(void)
{
    if (owned && owner == LWP_GetSelf()) return;
    owned = true;
    armed = false;
    gpu_gx_take();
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
    // TEX1 is the position / 8 on the 8x8 repeating dither map.
    Mtx eighth;
    guMtxScale(eighth, 1.0f / 8, 1.0f / 8, 1);
    GX_LoadTexMtxImm(eighth, GX_TEXMTX0, GX_MTX2x4);
    screen = false;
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
    GX_SetTexCoordGen(GX_TEXCOORD1, GX_TG_MTX2x4, GX_TG_POS, GX_TEXMTX0);
    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_POS, GX_POS_XY, GX_S16, 1);
    GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT1, GX_VA_TEX0, GX_TEX_ST, GX_U16, 9);
    // K0: the dither offset and blend mode 0's half; K1: mode 3's quarter and the STP alpha scale.
    GX_SetTevKColor(GX_KCOLOR0, (GXColor){4, 4, 4, 128});
    GX_SetTevKColor(GX_KCOLOR1, (GXColor){64, 64, 64, 224});
    GX_LoadTexObj(&dither_tex, GX_TEXMAP1);
}

static void set_scissor(Rect r)
{
    if (same(r, scissor)) return;
    scissor = r;
    GX_SetScissor(r.x - cx->win.x, r.y - cx->win.y, r.w, r.h);
}

static void pass_through(u8 stage)
{
    GX_SetTevAlphaIn(stage, GX_CA_ZERO, GX_CA_ZERO, GX_CA_ZERO, GX_CA_APREV);
    GX_SetTevAlphaOp(stage, GX_TEV_ADD, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
}

static void set_pipe(int tex, int pass, int blend, bool dither)
{
    const bool keyed = tex && screen;
    const int key = tex | pass << 2 | blend << 4 | dither << 6 | keyed << 7;
    if (key == pipe_key) return;
    pipe_key = key;
    const bool blended = pass == PASS_BLEND;
    GX_SetTevOrder(GX_TEVSTAGE0, tex ? GX_TEXCOORD0 : GX_TEXCOORDNULL, tex ? GX_TEXMAP0 : GX_TEXMAP_NULL, GX_COLOR0A0);
    if (tex == TEX_MODULATE)
        GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_RASC, GX_CC_ZERO);
    else if (keyed)
        GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_TEXC, GX_CC_ONE, GX_CC_ZERO);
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
    if (keyed) {
        // Colour inputs a and b are zero and the texel, so black gets the texture's alpha and the rest 0.
        GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA, GX_CA_ZERO);
        GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_COMP_BGR24_EQ, GX_TB_ZERO, GX_CS_SCALE_1, GX_TRUE, GX_TEVPREV);
    }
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
    if (keyed)
        GX_SetAlphaCompare(GX_LESS, 128, GX_AOP_AND, GX_ALWAYS, 0);
    else if (pass == PASS_CUTOUT || (blended && tex))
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

/* One vertex: x and y in half EFB pixels, s and t in 512ths of the texture. */
static inline void vertex(int x, int y, uint32_t rgba, uint32_t s, uint32_t t)
{
    wgPipe->U32 = (uint32_t)x << 16 | (y & 0xFFFF);
    wgPipe->U32 = rgba;
    wgPipe->U32 = s << 16 | t;
}

/* RAM VRAM to opaque RGB5A3 tiles, r.w x r.h texels with r.w a multiple of 4. */
static void to_texture(uint16_t *out, Rect r)
{
    const ProfileSlot slot = profile_enter(PROFILE_GX_COPY);
    const uint16_t *start = out;
    for (int y = 0; y < r.h; y += 4)
        for (int x = 0; x < r.w; x += 4) {
            const uint16_t *in = cx->vram + (r.y + y) * VRAM_W + r.x + x;
            for (int row = 0; row < 4; row++, in += VRAM_W)
                for (int i = 0; i < 4; i++) {
                    const unsigned p = y + row < r.h ? in[i] : 0;
                    *out++ = (uint16_t)(0x8000 | (p & 31) << 10 | (p & 0x3E0) | ((p >> 10) & 31));
                }
        }
    DCFlushRange((void *)start, (size_t)(out - start) * 2);
    GX_InvalidateTexAll();
    profile_enter(slot);
}

/* Texture coordinates are 256ths of a page; a held copy has its own size, and the page starts inside it. */
static void map_texture(const Held *held, int x, int y)
{
    if (held) {
        Mtx page;
        guMtxScale(page, 256.0f / held->rect.w, 256.0f / held->rect.h, 1);
        page[0][3] = (float)(x - held->rect.x) / held->rect.w;
        page[1][3] = (float)(y - held->rect.y) / held->rect.h;
        GX_LoadTexMtxImm(page, GX_TEXMTX1, GX_MTX2x4);
    }
    if (screen == (held != NULL)) return;
    screen = held != NULL;
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, screen ? GX_TEXMTX1 : GX_IDENTITY);
}

static void draw_texture(void *data, Rect r)
{
    GXTexObj t;
    GX_InitTexObj(&t, data, r.w, r.h, GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjLOD(&t, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GX_LoadTexObj(&t, GX_TEXMAP0);
    bound_data = NULL;
    armed = false;
    map_texture(NULL, 0, 0);
    set_pipe(TEX_RAW, PASS_OPAQUE, 0, false);
    set_scissor(r);
    const int x0 = (r.x - cx->win.x) * 2, y0 = (r.y - cx->win.y) * 2, x1 = x0 + r.w * 2, y1 = y0 + r.h * 2;
    GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, 4);
    vertex(x0, y0, UINT32_MAX, 0, 0);
    vertex(x1, y0, UINT32_MAX, 512, 0);
    vertex(x0, y1, UINT32_MAX, 0, 512);
    vertex(x1, y1, UINT32_MAX, 512, 512);
    GX_End();
    pending = true;
}

static bool overlap(Rect a, Rect b)
{
    return !empty(cross(a, b));
}

/* A held copy's pixels under r to RAM. A pixel whose colour did not change keeps its mask bit. */
static void resolve(Held *h, Rect r)
{
    r = cross(r, h->rect);
    if (empty(r)) return;
    if (pending) drain();
    const ProfileSlot slot = profile_enter(PROFILE_GX_COPY);
    const int tiles = h->rect.w >> 2, x0 = r.x - h->rect.x, y0 = r.y - h->rect.y;
    const size_t line = (size_t)tiles * 32;
    DCInvalidateRange(h->data + (y0 >> 2) * line, (((y0 + r.h + 3) >> 2) - (y0 >> 2)) * line);
    for (int y = y0; y < y0 + r.h; y++) {
        const uint16_t *in = (const uint16_t *)(h->data + (y >> 2) * line) + (y & 3) * 4;
        uint16_t *out = cx->vram + (h->rect.y + y) * VRAM_W + h->rect.x;
        for (int x = x0; x < x0 + r.w; x++) {
            const unsigned t = in[(x >> 2) * 16 + (x & 3)];
            const uint16_t p = (uint16_t)(((t >> 10) & 31) | (t & 0x3E0) | (t & 31) << 10);
            if ((out[x] & 0x7FFF) != p) out[x] = p;
        }
    }
    if (same(r, h->rect)) h->stale = false;
    profile_enter(slot);
}

/* The slot for a copy of win: its last one, else a free one, else the oldest. */
static Held *held_slot(void)
{
    Held *best = NULL;
    for (int i = 0; i < HELD_COUNT; i++) {
        Held *h = &cx->held[i];
        if (h->valid && same(h->rect, cx->win)) return h;
        if (!best || (best->valid && (!h->valid || h->age < best->age))) best = h;
    }
    if (best->valid && best->stale) resolve(best, best->rect);
    return best;
}

/* Copies the drawn win to its held texture. The GPU does it in order, so nothing waits. */
static void flush_efb(void)
{
    if (cx->efb != EFB_DIRTY) return;
    claim();
    Held *h = held_slot();
    for (int i = 0; i < HELD_COUNT; i++) {
        Held *other = &cx->held[i];
        if (other == h || !other->valid || !overlap(other->rect, cx->win)) continue;
        if (other->stale) resolve(other, other->rect);
        other->valid = false;
    }
    GX_SetTexCopySrc(0, 0, cx->win.w, cx->win.h);
    GX_SetTexCopyDst(cx->win.w, cx->win.h, GX_TF_RGB5A3, GX_FALSE);
    GX_CopyTex(h->data, GX_FALSE);
    GX_PixModeSync();
    GX_InvalidateTexAll();
    pending = true;
    bump(cx->win);
    h->rect = cx->win;
    h->sum = rect_sum(cx->win);
    h->age = ++ages;
    h->valid = h->stale = true;
    cx->efb = EFB_CLEAN;
}

/* Brings RAM up to date under r, which must not wrap. */
static void sync_rect(Rect r)
{
    if (cx->efb == EFB_DIRTY && overlap(r, cx->win)) flush_efb();
    for (int i = 0; i < HELD_COUNT; i++)
        if (cx->held[i].valid && cx->held[i].stale) resolve(&cx->held[i], r);
}

/* Before RAM changes under r: a stale copy there would overwrite the new pixels later. */
static void before_write(Rect r)
{
    if (cx->efb == EFB_DIRTY && overlap(r, cx->win)) flush_efb();
    for (int i = 0; i < HELD_COUNT; i++) {
        Held *h = &cx->held[i];
        if (!h->valid || !h->stale || !overlap(r, h->rect)) continue;
        if (contains(r, h->rect)) h->valid = h->stale = false;
        else resolve(h, h->rect);
    }
}

static void load_win(void)
{
    claim();
    cx->efb = EFB_CLEAN;
    for (int i = 0; i < HELD_COUNT; i++) {
        Held *h = &cx->held[i];
        if (!h->valid || !same(h->rect, cx->win) || h->sum != rect_sum(cx->win)) continue;
        draw_texture(h->data, cx->win);
        return;
    }
    sync_rect(cx->win);
    if (staging_busy) drain();
    to_texture((uint16_t *)staging, cx->win);
    draw_texture(staging, cx->win);
    staging_busy = true;
}

/* The EFB holds nothing of the new win yet; the scissor is relative to win, so it is set again. */
static void move_win(Rect next)
{
    flush_efb();
    cx->win = next;
    cx->efb = EFB_NONE;
    armed = false;
    epoch++;
    scissor = (Rect){-1, -1, 0, 0};
}

static Rect win_for(Rect area)
{
    return contains(cx->page, area) && cx->page.w <= EFB_W && cx->page.h <= EFB_H ? cx->page : area;
}

/* Makes win hold the area, loading the EFB if it holds something else. */
static bool use_area(Rect area)
{
    if (!contains(cx->win, area)) {
        const Rect next = win_for(align4(area, (Rect){0, 0, VRAM_W, VRAM_H}));
        if (next.w > EFB_W || next.h > EFB_H) return false;
        move_win(next);
    }
    claim();
    if (cx->efb == EFB_NONE) load_win();
    return true;
}

static bool prepare(const GxArea *a)
{
    if (armed && !memcmp(a, &armed_area, sizeof *a)) return true;
    const Rect area = area_rect(a);
    if (a->mask_check || empty(area) || !init()) return false;
    if (!use_area(area)) return false;
    set_scissor(area);
    armed = true;
    armed_area = *a;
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
                    const uint16_t *row = cx->vram + ((py + v) & (VRAM_H - 1)) * VRAM_W;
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
                    const uint16_t *row = cx->vram + ((py + v) & (VRAM_H - 1)) * VRAM_W;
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
                    const uint16_t *row = cx->vram + ((py + v) & (VRAM_H - 1)) * VRAM_W;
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
        t = &cx->pages[depth][page][variant];
    } else {
        WindowTex *w = NULL;
        for (int i = 0; i < WINDOWED_SLOTS && !w; i++) {
            WindowTex *c = &cx->windowed[i];
            if (c->tex.data && c->depth == depth && c->page == page && c->variant == variant && c->keys == keys) w = c;
        }
        if (!w) {
            w = &cx->windowed[cx->windowed_next++ % WINDOWED_SLOTS];
            w->depth = depth;
            w->page = page;
            w->variant = variant;
            w->keys = keys;
            w->tex.sum = ~sum;
            epoch++;
        }
        t = &w->tex;
    }
    if (t->data && t->sum == sum) return t;
    if (!t->data) {
        // Window slots change depth, so they get the largest size.
        t->data = take(t == &cx->pages[depth][page][variant] ? page_bytes[depth] : page_bytes[2]);
        if (!t->data) return NULL;
    } else if (pending) {
        drain();
    }
    const int columns = 64 << depth, split_at = VRAM_W - s->page_x;
    sync_rect((Rect){s->page_x, s->page_y, columns < split_at ? columns : split_at, 256});
    if (columns > split_at) sync_rect((Rect){0, s->page_y, columns - split_at, 256});
    build_page(t, depth, s->page_x, s->page_y, variant, s);
    t->sum = sum;
    DCFlushRange(t->data, page_bytes[depth]);
    GX_InvalidateTexAll();
    bound_data = NULL;
    return t;
}

/* The CLUT in TMEM, loaded only when no slot has it. Returns its slot. */
static int load_tlut(int x, int y, int entries, bool semi)
{
    const uint32_t sum = run_sum(x, y, entries);
    const int context = (int)(cx - contexts);
    const unsigned set = ((unsigned)x >> 4 ^ (unsigned)y * 5 ^ (unsigned)semi * 37) % TLUT_SETS;
    const int first = entries == 16 ? (int)set * TLUT_WAYS : TLUT_SMALL, ways = entries == 16 ? TLUT_WAYS : TLUT_LARGE;
    int slot = -1;
    for (int i = first; i < first + ways; i++) {
        const Tlut *t = &tluts[i];
        if (!t->used || t->x != x || t->y != y || t->semi != semi || t->context != context) continue;
        if (t->sum == sum) return i;
        slot = i;
    }
    if (slot < 0) slot = first + (entries == 16 ? tlut_next[set]++ : tlut_large_next++) % ways;
    sync_rect((Rect){x, y, entries < VRAM_W - x ? entries : VRAM_W - x, 1});
    const size_t bytes = (size_t)entries * 2;
    if (tlut_at + bytes > TLUT_RING_BYTES) {
        if (pending) drain();
        tlut_at = 0;
    }
    uint16_t *out = (uint16_t *)(tlut_ring + tlut_at);
    tlut_at += bytes;
    const uint16_t *row = cx->vram + y * VRAM_W;
    Tlut *t = &tluts[slot];
    *t = (Tlut){.x = x, .y = y, .context = context, .sum = sum, .serial = t->serial + 1, .semi = semi, .used = true};
    const ProfileSlot profile = profile_enter(PROFILE_GX_TEXTURE);
    for (int i = 0; i < entries; i++) {
        const unsigned p = row[(x + i) & (VRAM_W - 1)];
        out[i] = to_rgb5a3(p, semi);
        if (p) {
            if (p & 0x8000) t->stp = true;
            else t->opaque = true;
        }
    }
    profile_enter(profile);
    DCFlushRange(out, bytes);
    GXTlutObj tlut;
    GX_InitTlutObj(&tlut, out, GX_TL_RGB5A3, entries);
    GX_LoadTlut(&tlut, (u32)slot);
    pending = true;
    if (bound_slot == slot) bound_data = NULL;
    return slot;
}

/* The held copy that has a whole 15-bit page, for tracks whose big screens show the last picture. */
static const Held *held_page(const GxStyle *s)
{
    const Rect page = {s->page_x, s->page_y, 256, 256};
    if (s->depth < 2 || s->u_keep != 0xFF || s->u_set || s->v_keep != 0xFF || s->v_set) return NULL;
    for (int i = 0; i < HELD_COUNT; i++) {
        const Held *h = &cx->held[i];
        if (h->valid && contains(h->rect, page) && h->sum == rect_sum(h->rect)) return h;
    }
    return NULL;
}

static void bind_held(const Held *h, const GxStyle *s)
{
    if (screen && bound_data == h->data) {
        map_texture(h, s->page_x, s->page_y);
        return;
    }
    GXTexObj obj;
    GX_InitTexObj(&obj, h->data, h->rect.w, h->rect.h, GX_TF_RGB5A3, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjLOD(&obj, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GX_LoadTexObj(&obj, GX_TEXMAP0);
    map_texture(h, s->page_x, s->page_y);
    bound_data = h->data;
    bound_slot = -1;
}

static void load_texture(void *data, int depth, int slot)
{
    map_texture(NULL, 0, 0);
    if (data == bound_data && slot == bound_slot) return;
    GXTexObj obj;
    if (depth < 2)
        GX_InitTexObjCI(&obj, data, 256, 256, depth ? GX_TF_CI8 : GX_TF_CI4, GX_REPEAT, GX_REPEAT, GX_FALSE, (u32)slot);
    else
        GX_InitTexObj(&obj, data, 256, 256, GX_TF_RGB5A3, GX_REPEAT, GX_REPEAT, GX_FALSE);
    GX_InitTexObjLOD(&obj, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GX_LoadTexObj(&obj, GX_TEXMAP0);
    bound_data = data;
    bound_slot = slot;
}

static bool bind(const GxStyle *s, bool *opaque, bool *stp)
{
    const int depth = s->depth > 2 ? 2 : s->depth;
    const uint32_t page = (uint32_t)s->page_x << 16 | (uint32_t)s->page_y << 4 | (uint32_t)depth << 1 | s->semi;
    const uint32_t window = (uint32_t)s->u_keep | (uint32_t)s->u_set << 8 | (uint32_t)s->v_keep << 16 | (uint32_t)s->v_set << 24;
    const uint32_t clut = depth < 2 ? (uint32_t)s->clut_x << 16 | (uint32_t)s->clut_y : 0;
    Bound *b = &bounds[(page >> 22 ^ page >> 1 ^ clut >> 20 ^ clut * 7) % BOUND_COUNT];
    if (b->epoch == epoch && b->page == page && b->window == window && b->clut == clut &&
        (b->slot < 0 || b->serial == tluts[b->slot].serial)) {
        load_texture(b->data, depth, b->slot);
        *opaque = b->opaque;
        *stp = b->stp;
        return true;
    }
    // Pixels drawn into a texture page or CLUT change its version before the caches are checked.
    bool feedback = false;
    Rect parts[4];
    int n = split(s->page_x, s->page_y, 64 << depth, 256, parts);
    if (depth < 2) n += split(s->clut_x, s->clut_y, depth ? 256 : 16, 1, parts + n);
    for (int i = 0; i < n; i++)
        if (overlap(parts[i], cx->win)) {
            feedback = true;
            flush_efb();
        }
    const Held *held = held_page(s);
    if (held) {
        bind_held(held, s);
        *opaque = true;
        *stp = false;
        return true;
    }
    PageTex *t = get_page(s, s->semi);
    if (!t) return false;
    int slot = -1;
    if (depth < 2) {
        slot = load_tlut(s->clut_x, s->clut_y, depth ? 256 : 16, s->semi);
        *opaque = tluts[slot].opaque;
        *stp = tluts[slot].stp;
    } else {
        *opaque = t->opaque;
        *stp = t->stp;
    }
    load_texture(t->data, depth, slot);
    if (!feedback)
        *b = (Bound){page, window, clut, epoch, slot < 0 ? 0 : tluts[slot].serial, t->data, (int16_t)slot, *opaque, *stp};
    return true;
}

/* Vertices move half a pixel: the PS1 samples whole coordinates, GX samples pixel centres.
 * Texels move too: the PS1 samples texel floor(u + 0.5) of the interpolated coordinate. */
static void emit(const GxVertex *v, int count, u8 primitive)
{
    profile_prim();
    GX_Begin(primitive, GX_VTXFMT1, count);
    for (int i = 0; i < count; i++)
        vertex((v[i].x - cx->win.x) * 2 + 1, (v[i].y - cx->win.y) * 2 + 1,
               (uint32_t)v[i].r << 24 | (uint32_t)v[i].g << 16 | (uint32_t)v[i].b << 8 | 255,
               (uint32_t)v[i].u * 2 + 1, (uint32_t)v[i].v * 2 + 1);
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
    cx->efb = EFB_DIRTY;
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
    if (!ready) return;
    const Rect area = cross(area_rect(a), (Rect){0, 0, VRAM_W, VRAM_H});
    sync_rect(area);
    before_write(area);
}

void gpu_gx_soft_end(const GxArea *a)
{
    if (!ready) return;
    const Rect area = cross(area_rect(a), (Rect){0, 0, VRAM_W, VRAM_H});
    bump(area);
    if (overlap(area, cx->win)) {
        cx->efb = EFB_NONE;
        armed = false;
    }
}

void gpu_gx_sync(int x, int y, int w, int h)
{
    if (!ready) return;
    Rect parts[4];
    const int n = split(x, y, w, h, parts);
    for (int i = 0; i < n; i++) sync_rect(parts[i]);
}

void gpu_gx_before_write(int x, int y, int w, int h)
{
    if (!ready) return;
    Rect parts[4];
    const int n = split(x, y, w, h, parts);
    for (int i = 0; i < n; i++) before_write(parts[i]);
}

void gpu_gx_written(int x, int y, int w, int h)
{
    if (!ready) return;
    Rect parts[4];
    const int n = split(x, y, w, h, parts);
    for (int i = 0; i < n; i++) {
        bump(parts[i]);
        if (overlap(parts[i], cx->win)) {
            cx->efb = EFB_NONE;
            armed = false;
        }
    }
}

bool gpu_gx_fill(int x, int y, int w, int h, int r, int g, int b, const GxArea *a)
{
    if (!init()) return false;
    Rect parts[4];
    if (split(x, y, w, h, parts) != 1) return false;
    const Rect area = align4(area_rect(a), (Rect){0, 0, VRAM_W, VRAM_H});
    if (!same(parts[0], area) || area.w > EFB_W || area.h > EFB_H) return false;
    const Rect win = win_for(area);
    if (same(win, area)) {
        // The fill replaces every pixel, so what the EFB and the copies have of this area can go.
        if (same(cx->win, area)) cx->efb = EFB_NONE;
        else move_win(area);
        before_write(area);
        claim();
    } else if (!use_area(area)) {
        return false;
    }
    armed = false;
    set_pipe(TEX_NONE, PASS_OPAQUE, 0, false);
    set_scissor(area);
    const uint32_t rgba = (uint32_t)r << 24 | (uint32_t)g << 16 | (uint32_t)b << 8 | 255;
    GX_Begin(GX_TRIANGLESTRIP, GX_VTXFMT1, 4);
    const int x0 = (area.x - cx->win.x) * 2, y0 = (area.y - cx->win.y) * 2, x1 = x0 + area.w * 2, y1 = y0 + area.h * 2;
    vertex(x0, y0, rgba, 0, 0);
    vertex(x1, y0, rgba, 0, 0);
    vertex(x0, y1, rgba, 0, 0);
    vertex(x1, y1, rgba, 0, 0);
    GX_End();
    pending = true;
    cx->efb = EFB_DIRTY;
    return true;
}

void gpu_gx_yield(void)
{
    if (!ready) return;
    flush_efb();
    cx->efb = EFB_NONE;
    armed = false;
    owned = false;
}

void gpu_gx_select(int context)
{
    if (cx == &contexts[context]) return;
    if (ready) {
        flush_efb();
        cx->efb = EFB_NONE;
    }
    cx = &contexts[context];
    armed = false;
    epoch++;
    scissor = (Rect){-1, -1, 0, 0};
}

bool gpu_gx_picture(int x, int y, int w, int h, GxPicture *out)
{
    const Rect r = {x, y, w, h};
    if (!ready) return false;
    if (cx->efb == EFB_DIRTY && overlap(r, cx->win)) flush_efb();
    for (int i = 0; i < HELD_COUNT; i++) {
        const Held *h1 = &cx->held[i];
        if (!h1->valid || !contains(h1->rect, r) || h1->sum != rect_sum(h1->rect)) continue;
        *out = (GxPicture){h1->data, h1->rect.w, h1->rect.h, x - h1->rect.x, y - h1->rect.y, h1->age};
        return true;
    }
    return false;
}

const uint16_t *gpu_gx_pixels(int x, int y, int w, int h)
{
    gpu_gx_sync(x, y, w, h);
    return cx->vram;
}

uint32_t gpu_gx_version(int x, int y, int w, int h)
{
    Rect parts[4];
    const int n = split(x, y, w, h, parts);
    uint32_t sum = 0;
    for (int i = 0; i < n; i++) sum += rect_sum(parts[i]);
    return sum;
}

#endif
