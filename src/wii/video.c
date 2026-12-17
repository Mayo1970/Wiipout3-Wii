/* GX output for the Wii window: each field's picture is a full-screen RGB565
 * texture copied into the XFBs that the VI shows in turn. */
#include "video.h"

#include <gccore.h>
#include <malloc.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { FIFO_BYTES = 256 << 10, TEX_MAX_W = 1024, TEX_MAX_H = 512 };

static GXRModeObj *mode;
static void *xfb[2];
static int back;
static void *on_screen;
static void *fifo;
static uint16_t *texels;
static uint32_t pic_w, pic_h, tex_w, tex_h;
static bool have_picture;

static void clear_xfb(void *buffer)
{
    VIDEO_ClearFrameBuffer(mode, buffer, COLOR_BLACK);
    console_init(buffer, 20, 20, mode->fbWidth, mode->xfbHeight, mode->fbWidth * VI_DISPLAY_PIX_SZ);
}

void video_init(void)
{
    VIDEO_Init();
    mode = VIDEO_GetPreferredMode(NULL);
    // The XFB must be uncached-addressable, hence K0 to K1.
    xfb[0] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
    xfb[1] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(mode));
    on_screen = xfb[0];
    clear_xfb(xfb[1]);
    clear_xfb(xfb[0]);
    VIDEO_Configure(mode);
    VIDEO_SetNextFramebuffer(xfb[0]);
    VIDEO_SetBlack(false);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    // Interlaced modes need a second field before the picture is stable.
    if (mode->viTVMode & VI_INTERLACE) VIDEO_WaitVSync();
}

bool video_start_gx(void)
{
    fifo = memalign(32, FIFO_BYTES);
    texels = memalign(32, TEX_MAX_W * TEX_MAX_H * 2);
    if (!fifo || !texels) return false;
    memset(fifo, 0, FIFO_BYTES);
    GX_Init(fifo, FIFO_BYTES);
    const uint32_t w = mode->fbWidth, h = mode->efbHeight;
    GX_SetViewport(0, 0, w, h, 0, 1);
    GX_SetScissor(0, 0, w, h);
    const uint32_t lines = GX_SetDispCopyYScale(GX_GetYScaleFactor(h, mode->xfbHeight));
    GX_SetDispCopySrc(0, 0, w, h);
    GX_SetDispCopyDst(w, lines);
    GX_SetCopyFilter(mode->aa, mode->sample_pattern, GX_TRUE, mode->vfilter);
    GX_SetFieldMode(mode->field_rendering, mode->viHeight == 2 * mode->xfbHeight);
    GX_SetPixelFmt(mode->aa ? GX_PF_RGBA6_Z24 : GX_PF_RGB8_Z24, GX_ZC_LINEAR);
    GX_SetDispCopyGamma(GX_GM_1_0);
    GX_SetCopyClear((GXColor){0, 0, 0, 255}, GX_MAX_Z24);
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
    // Clears the EFB, so the first field has no stale pixels to copy.
    GX_CopyDisp(xfb[0], GX_TRUE);
    GX_DrawDone();
    return true;
}

/* RGB24 rows to 4x4 RGB565 tiles, the layout GX reads; padding texels stay black. */
static void convert_picture(const uint8_t *rgb)
{
    uint16_t *out = texels;
    for (uint32_t ty = 0; ty < tex_h; ty += 4) {
        for (uint32_t tx = 0; tx < tex_w; tx += 4) {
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
    DCFlushRange(texels, tex_w * tex_h * 2);
    GX_InvalidateTexAll();
}

static void draw_picture(void)
{
    GXTexObj texture;
    GX_InitTexObj(&texture, texels, tex_w, tex_h, GX_TF_RGB565, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjLOD(&texture, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GX_LoadTexObj(&texture, GX_TEXMAP0);
    const float w = mode->fbWidth, h = mode->efbHeight;
    const float s = (float)pic_w / tex_w, t = (float)pic_h / tex_h;
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    GX_Position2f32(0, 0);
    GX_TexCoord2f32(0, 0);
    GX_Position2f32(w, 0);
    GX_TexCoord2f32(s, 0);
    GX_Position2f32(w, h);
    GX_TexCoord2f32(s, t);
    GX_Position2f32(0, h);
    GX_TexCoord2f32(0, t);
    GX_End();
}

void video_present(const LinkFrame *frame, const uint8_t *rgb)
{
    if (rgb && frame->width && frame->height) {
        pic_w = frame->width;
        pic_h = frame->height;
        tex_w = (pic_w + 3) & ~3u;
        tex_h = (pic_h + 3) & ~3u;
        convert_picture(rgb);
        have_picture = true;
    }
    if (have_picture) draw_picture();
    GX_CopyDisp(xfb[back], GX_TRUE);
    GX_DrawDone();
    VIDEO_SetNextFramebuffer(xfb[back]);
    VIDEO_Flush();
    on_screen = xfb[back];
    back ^= 1;
}

void video_show_error_console(void)
{
    clear_xfb(on_screen);
}
