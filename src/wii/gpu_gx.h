/* The GX path for the PS1 GPU on the Wii. gpu.c decodes GP0 and hands primitives here; the EFB holds one
 * VRAM rectangle (the drawing area), and VRAM in RAM is brought up to date when the CPU reads it. */
#ifndef SHIP_WII_GPU_GX_H
#define SHIP_WII_GPU_GX_H

#include <stdbool.h>
#include <stdint.h>

/* G's own VRAM, and the one that Classic draws G's recorded scenes into. One is selected at a time. */
enum { GPU_GX_GAME, GPU_GX_SCENE, GPU_GX_CONTEXTS };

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

/* A picture inside an RGB5A3 texture of tex_w x tex_h; age changes with each new copy. */
typedef struct {
    void *data;
    int tex_w, tex_h, x, y;
    uint32_t age;
} GxPicture;

void gpu_gx_vram(int context, uint16_t *vram);
void gpu_gx_select(int context);
void gpu_gx_colour(int mode);
/* The page that is drawn for the window. Two views inside it then stay in the EFB together,
 * so gpu_gx_picture has the whole page. */
void gpu_gx_page(int context, int x, int y, int w, int h);

/* False when GX cannot draw the primitive: gpu.c rasterises it between gpu_gx_soft_begin and _end. */
bool gpu_gx_poly(const GxVertex *v, int count, const GxStyle *s, const GxArea *a);
bool gpu_gx_rect(const GxVertex *corner, int w, int h, const GxStyle *s, const GxArea *a);
bool gpu_gx_line(const GxVertex *v, bool semi, int blend, bool dither, const GxArea *a);
void gpu_gx_soft_begin(const GxArea *a);
void gpu_gx_soft_end(const GxArea *a);

/* Rectangles may wrap around VRAM. sync brings drawn pixels into RAM before RAM is read there;
 * before_write and written go around a write to RAM. */
void gpu_gx_sync(int x, int y, int w, int h);
void gpu_gx_before_write(int x, int y, int w, int h);
void gpu_gx_written(int x, int y, int w, int h);
/* GP0(0x02) in drawing area a. False when RAM must take the fill instead. */
bool gpu_gx_fill(int x, int y, int w, int h, int r, int g, int b, const GxArea *a);

/* Makes the calling thread the one that writes GX commands. */
void gpu_gx_take(void);
/* The window calls this before it draws: the EFB is the window's until a primitive is drawn again. */
void gpu_gx_yield(void);
/* The displayed rectangle as a texture, when GX drew it last; false when RAM has it. */
bool gpu_gx_picture(int x, int y, int w, int h, GxPicture *out);
/* VRAM itself, with the rectangle up to date. */
const uint16_t *gpu_gx_pixels(int x, int y, int w, int h);
/* Changes when a write or a drawing touches the rectangle. */
uint32_t gpu_gx_version(int x, int y, int w, int h);

#endif
