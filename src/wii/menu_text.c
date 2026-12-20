#include "menu_text.h"
#include "mem2.h"

#include <gccore.h>
#include <string.h>

/* One I8 texture with a cell per shape. The empty margin keeps linear filtering inside the cell. */
enum { CELLS = 8, CELL_W = 40, CELL_H = 20, MARGIN = 2, TEX_W = CELLS * CELL_W, TEX_H = CELLS * CELL_H };
_Static_assert(LINK_MENU_SHAPES == CELLS * CELLS && LINK_MENU_ROWS + 2 * MARGIN <= CELL_H, "one cell per shape");

static uint8_t *texels;
static LinkMenuShape cached[LINK_MENU_SHAPES];

bool menu_text_init(void)
{
    texels = mem2_calloc(TEX_W, TEX_H);
    if (!texels) return false;
    DCFlushRange(texels, TEX_W * TEX_H);
    return true;
}

static void write_shape(unsigned index, const LinkMenuShape *shape)
{
    for (int y = 0; y < CELL_H; y++)
        for (int x = 0; x < CELL_W; x++) {
            const int row = y - MARGIN, column = x - MARGIN;
            const bool ink = row >= 0 && row < LINK_MENU_ROWS && column >= 0 && column < shape->width &&
                             (shape->row[row] >> column & 1);
            const int tx = (int)(index % CELLS) * CELL_W + x, ty = (int)(index / CELLS) * CELL_H + y;
            // I8 tiles are 8x4 texels.
            texels[(ty >> 2) * TEX_W * 4 + (tx >> 3) * 32 + (ty & 3) * 8 + (tx & 7)] = ink ? 255 : 0;
        }
}

/* A menu carries only the shapes it uses. The others stay, because GX can still draw an older frame. */
static void update_shapes(const LinkMenu *menu)
{
    bool changed = false;
    for (unsigned i = 0; i < LINK_MENU_SHAPES; i++) {
        if (!menu->shapes[i].width || !memcmp(&cached[i], &menu->shapes[i], sizeof cached[i])) continue;
        cached[i] = menu->shapes[i];
        write_shape(i, &cached[i]);
        changed = true;
    }
    if (!changed) return;
    DCFlushRange(texels, TEX_W * TEX_H);
    GX_InvalidateTexAll();
}

static void corner(float x, float y, float s, float t)
{
    GX_Position2f32(x, y);
    GX_TexCoord2f32(s / TEX_W, t / TEX_H);
}

void menu_text_draw(const LinkFrame *frame, const LinkMenu *menu, float x, float y, float w, float h)
{
    // src/menu_ink.c's colours. The alpha is the TEV's edge offset.
    static const GXColor colours[LINK_MENU_STYLES] = {
        [LINK_MENU_NORMAL] = {239, 237, 224, 64},
        [LINK_MENU_SELECTED] = {255, 180, 32, 64},
        [LINK_MENU_MUTED] = {157, 155, 147, 64},
        [LINK_MENU_FRONT_NORMAL] = {16, 16, 16, 64},
        [LINK_MENU_FRONT_SELECTED] = {214, 214, 206, 64},
        [LINK_MENU_FRONT_MUTED] = {66, 58, 49, 64},
    };
    if (!frame->menu_glyphs || !frame->width || !frame->height) return;
    update_shapes(menu);
    GXTexObj texture;
    GX_InitTexObj(&texture, texels, TEX_W, TEX_H, GX_TF_I8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjLOD(&texture, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    GX_LoadTexObj(&texture, GX_TEXMAP0);
    GX_SetTevColorIn(GX_TEVSTAGE0, GX_CC_ZERO, GX_CC_ZERO, GX_CC_ZERO, GX_CC_KONST);
    GX_SetTevKColorSel(GX_TEVSTAGE0, GX_TEV_KCSEL_K0);
    // (coverage - 1/4) * 2 sharpens the filtered edge and keeps the outline at half coverage.
    GX_SetTevAlphaIn(GX_TEVSTAGE0, GX_CA_KONST, GX_CA_ZERO, GX_CA_ZERO, GX_CA_TEXA);
    GX_SetTevAlphaOp(GX_TEVSTAGE0, GX_TEV_SUB, GX_TB_ZERO, GX_CS_SCALE_2, GX_TRUE, GX_TEVPREV);
    GX_SetTevKAlphaSel(GX_TEVSTAGE0, GX_TEV_KASEL_K0_A);
    GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    const float sx = w / frame->width, sy = h / frame->height;
    for (unsigned style = 0; style < LINK_MENU_STYLES; style++) {
        unsigned count = 0;
        for (unsigned i = 0; i < frame->menu_glyphs; i++) count += menu->glyphs[i].style == style;
        if (!count) continue;
        GX_SetTevKColor(GX_KCOLOR0, colours[style]);
        GX_Begin(GX_QUADS, GX_VTXFMT0, (u16)(count * 4));
        for (unsigned i = 0; i < frame->menu_glyphs; i++) {
            const LinkMenuGlyph *g = &menu->glyphs[i];
            if (g->style != style) continue;
            const float x0 = x + g->x * sx, x1 = x0 + g->w * sx, y0 = y + g->y * sy, y1 = y0 + g->h * sy;
            const float s0 = (g->shape % CELLS) * CELL_W + MARGIN, s1 = s0 + menu->shapes[g->shape].width;
            const float t0 = (g->shape / CELLS) * CELL_H + MARGIN, t1 = t0 + LINK_MENU_ROWS;
            corner(x0, y0, s0, t0);
            corner(x1, y0, s1, t0);
            corner(x1, y1, s1, t1);
            corner(x0, y1, s0, t1);
        }
        GX_End();
    }
}
