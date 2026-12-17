/* The GX path for G's GPU on the Wii. gpu.c decodes GP0 and hands primitives here; the EFB holds
 * one VRAM rectangle (the drawing area) and VRAM in RAM stays the copy that textures, reads and scanout use. */
#ifndef SHIP_WII_GPU_GX_H
#define SHIP_WII_GPU_GX_H

#include <stdbool.h>
#include <stdint.h>

/* Screen position after the drawing offset, texel coordinate and 8-bit colour, as gpu.c has them. */
typedef struct {
    int x, y, u, v, r, g, b;
} GxVertex;

typedef struct {
    bool textured, semi, raw, dither;
    int depth, page_x, page_y, blend, clut_x, clut_y;
    int u_keep, u_set, v_keep, v_set;
} GxStyle;

/* The drawing area, inclusive, and whether the primitive must test the mask bit. */
typedef struct {
    int x0, y0, x1, y1;
    bool mask_check;
} GxArea;

void gpu_gx_vram(uint16_t *vram, uint8_t *vram_hi);
void gpu_gx_colour(int mode);

/* False when GX cannot draw the primitive: gpu.c rasterises it between gpu_gx_soft_begin and _end. */
bool gpu_gx_poly(const GxVertex *v, int count, const GxStyle *s, const GxArea *a);
bool gpu_gx_rect(const GxVertex *corner, int w, int h, const GxStyle *s, const GxArea *a);
bool gpu_gx_line(const GxVertex *v, bool semi, int blend, bool dither, const GxArea *a);
void gpu_gx_soft_begin(const GxArea *a);
void gpu_gx_soft_end(const GxArea *a);

/* Rectangles may wrap around VRAM. sync brings the EFB's pixels into RAM before RAM is read;
 * written follows a write to RAM; fill follows GP0(0x02), which RAM already has, in drawing area a. */
void gpu_gx_sync(int x, int y, int w, int h);
void gpu_gx_written(int x, int y, int w, int h);
void gpu_gx_fill(int x, int y, int w, int h, int r, int g, int b, const GxArea *a);

/* The window thread calls this before it draws: the EFB is the window's until G draws again. */
void gpu_gx_yield(void);

#endif
