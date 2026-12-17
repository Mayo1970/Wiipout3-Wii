/* Derived from ag3-decomp; game-code notice: src/game/UPSTREAM_NOTICE. */
#include "scene_submit.h"
#include "wipe/gpu.h"
#include "scene_record.h"
#include <string.h>

static void scene_vertex(Gte *gte, const SVECTOR *vertex)
{
    u32 xy = (u16)vertex->vx | ((u32)(u16)vertex->vy << 16);
    u32 z = (u16)vertex->vz | ((u32)(u16)vertex->pad << 16);
    gte_write_data(gte, 0, xy);
    gte_write_data(gte, 1, z);
}

static void record_sky(const ShipRenderer *renderer, const GridPrimitiveSet *rec, const MATRIX *view, int cell)
{
    SceneSky sky = { .head = { SCENE_SKY, 0, sizeof sky },
        .cell = cell & 63,
        .screen = gte_read_ctrl(renderer->gte, 26),
        .azimuth = scene_grid_azimuth_offset,
        .geometry = { (int32_t)gte_read_ctrl(renderer->gte, 24) >> 16,
                      (int32_t)gte_read_ctrl(renderer->gte, 25) >> 16 } };
    for (unsigned k = 0; k < 9; k++) sky.rotation[k] = view->m[k / 3][k % 3];
    for (unsigned k = 0; k < 3; k++) sky.translation[k] = view->t[k];
    ship_scene_sky(&sky);
    if (ship_scene_classic) {
        ship_scene_classic_sky(rec,scene_sky_vertices,scene_sky_colors);
        return;
    }

    const bool check = ship_scene_check_projection();
    Gte gte;
    if (check) {
        gte = (Gte){ 0 };
        for (unsigned i = 0; i < 5; i++) {
            const uint32_t hi = i == 4 ? 0 : (uint16_t)sky.rotation[i * 2 + 1];
            gte_write_ctrl(&gte, i, (uint16_t)sky.rotation[i * 2] | hi << 16);
        }
        for (unsigned i = 0; i < 3; i++) gte_write_ctrl(&gte, i + 5, sky.translation[i]);
        for (unsigned i = 0; i < 2; i++) gte_write_ctrl(&gte, i + 24, (uint32_t)(uint16_t)sky.geometry[i] << 16);
        gte_write_ctrl(&gte, 26, sky.screen);
    }
    for (int row = 0; row < SCENE_SKY_SECTORS; row++) {
        const unsigned color0 = (row + cell) & 63, color1 = (color0 + 1) & 63;
        const bool retail = row < SCENE_SKY_ROWS;
        const SVECTOR *rows[2];
        for (int i = 0; i < 2; i++) {
            const int at = (row + i) & 63;
            rows[i] = at <= SCENE_SKY_ROWS ? scene_sky_vertices[at] :
                ship_sky_extension[at - SCENE_SKY_ROWS - 1];
        }
        for (unsigned col = 0; col < SCENE_SKY_COLUMNS; col++) {
            const unsigned at = col < 7 ? col : 8;
            const SVECTOR *corner[4] = { &rows[0][at], &rows[0][at + 1], &rows[1][at], &rows[1][at + 1] };
            SceneDraw draw = { .corners = 4 };
            const void *xy[4];
            if (col == 7) {
                /* UVs, page and CLUT were assigned at resource load, not
                 * produced by projection. */
                const POLY_FT4 *strip = &rec->strip[color0];
                draw.flags = SCENE_DRAW_TEXTURED;
                draw.tpage = strip->tpage;
                draw.clut = strip->clut;
                const uint8_t *uv[4] = { PSYZ_PRIM_AT(strip, u0), PSYZ_PRIM_AT(strip, u1),
                                         PSYZ_PRIM_AT(strip, u2), PSYZ_PRIM_AT(strip, u3) };
                for (unsigned k = 0; k < 4; k++) {
                    draw.uv[k] = uv[k][0] | (uint16_t)uv[k][1] << 8;
                    memcpy(draw.color[k], PSYZ_PRIM_AT(strip, r0), 3);
                }
                if (check && retail) {
                    xy[0] = PSYZ_PRIM_AT(strip, x0); xy[1] = PSYZ_PRIM_AT(strip, x1);
                    xy[2] = PSYZ_PRIM_AT(strip, x2); xy[3] = PSYZ_PRIM_AT(strip, x3);
                }
            } else {
                for (unsigned k = 0; k < 4; k++) {
                    const uint32_t rgb = scene_sky_colors[k < 2 ? color0 : color1][col + (k & 1)];
                    for (unsigned c = 0; c < 3; c++) draw.color[k][c] = (uint8_t)(rgb >> (c * 8));
                }
                if (check && retail) {
                    const POLY_G4 *grid = &rec->grid[row][col];
                    xy[0] = PSYZ_PRIM_AT(grid, x0); xy[1] = PSYZ_PRIM_AT(grid, x1);
                    xy[2] = PSYZ_PRIM_AT(grid, x2); xy[3] = PSYZ_PRIM_AT(grid, x3);
                }
            }
            int32_t xyz[4][3];
            for (unsigned k = 0; k < 4; k++) {
                xyz[k][0] = corner[k]->vx; xyz[k][1] = corner[k]->vy; xyz[k][2] = corner[k]->vz;
                if (check && retail) {
                    const uint32_t actual = psyz_prim_get32(xy[k]);
                    scene_vertex(&gte, corner[k]);
                    gte_execute(&gte, 0x4a180001);
                    ship_scene_projection(gte_read_data(&gte, 14), actual, "sky");
                }
            }
            ship_scene_draw(SCENE_MESH_SKY + row * SCENE_SKY_COLUMNS + col, xyz, draw);
        }
    }
}

static void project_sky(Gte *gte, GridPrimitiveSet *rec, int cell)
{
    register s32 row;
    register s32 next;
    s32 col;
    s32 k;
    POLY_G4 *g4;
    POLY_FT4 *node;
    SVECTOR *row0;
    SVECTOR *row1;
    u32 *colour0;
    u32 *colour1;
    for (row = 0; row < 25; row = next) {
        node = &rec->strip[(cell + row) & 63];
        u_char *d0, *d1, *d2, *d3;
        g4 = &rec->grid[row][0];
        k = (row + cell) & 0x3f;
        colour0 = scene_sky_colors[k];
        colour1 = scene_sky_colors[(k + 1) & 0x3f];
        row0 = scene_sky_vertices[row];
        row1 = scene_sky_vertices[row + 1];
        d0 = PSYZ_PRIM_AT(node, x0);
        d1 = PSYZ_PRIM_AT(node, x1);
        d2 = PSYZ_PRIM_AT(node, x2);
        d3 = PSYZ_PRIM_AT(node, x3);
        next = row + 1;
        for (col = 6; col >= 0; col--) {
            scene_vertex(gte, row0++);
            gte_execute(gte, 0x4a180001);
            psyz_prim_put32(PSYZ_PRIM_AT(g4, r0), *colour0);
            { u32 xy = gte_read_data(gte, 14); psyz_prim_put32(PSYZ_PRIM_AT(g4, x0), xy); }
            scene_vertex(gte, row1);
            gte_execute(gte, 0x4a180001);
            psyz_prim_put32(PSYZ_PRIM_AT(g4, r2), *colour1);
            { u32 xy = gte_read_data(gte, 14); psyz_prim_put32(PSYZ_PRIM_AT(g4, x2), xy); }
            scene_vertex(gte, row0);
            gte_execute(gte, 0x4a180001);
            psyz_prim_put32(PSYZ_PRIM_AT(g4, r1), *++colour0);
            { u32 xy = gte_read_data(gte, 14); psyz_prim_put32(PSYZ_PRIM_AT(g4, x1), xy); }
            scene_vertex(gte, ++row1);
            gte_execute(gte, 0x4a180001);
            psyz_prim_put32(PSYZ_PRIM_AT(g4, r3), *++colour1);
            { u32 xy = gte_read_data(gte, 14); psyz_prim_put32(PSYZ_PRIM_AT(g4, x3), xy); }
            g4++;
        }
        row0++;
        row1++;
        scene_vertex(gte, row0);
        gte_execute(gte, 0x4a180001);
        row0++;
        { u32 xy = gte_read_data(gte, 14); psyz_prim_put32(d0, xy); }
        scene_vertex(gte, row0);
        gte_execute(gte, 0x4a180001);
        { u32 xy = gte_read_data(gte, 14); psyz_prim_put32(d1, xy); }
        scene_vertex(gte, row1);
        gte_execute(gte, 0x4a180001);
        row1++;
        { u32 xy = gte_read_data(gte, 14); psyz_prim_put32(d2, xy); }
        scene_vertex(gte, row1);
        gte_execute(gte, 0x4a180001);
        { u32 xy = gte_read_data(gte, 14); psyz_prim_put32(d3, xy); }
    }
}

void ship_sky_materialize(ShipSkyProjection *sky, GridPrimitiveSet *rec)
{
    project_sky(&sky->gte, rec, sky->cell);
    sky->pending = false;
}

/* Primitive words are PS1 memory; GP0 takes host values. */
static void redraw_words(const void *packet, unsigned count)
{
    uint32_t words[9];
    for (unsigned i = 0; i < count; i++) words[i] = psyz_prim_get32((const u_char *)packet + i * 4);
    gpu_gp0_list(words, (int)count);
}

void ship_sky_redraw(const ShipClassicSky *saved)
{
    /* Never patch the live view that reclaimed this buffer. Strip materials
     * belong to the circuit and are unaffected by frame buffer reuse. */
    GridPrimitiveSet scratch;
    memcpy(scratch.strip, saved->grid->strip, sizeof scratch.strip);
    Gte gte = saved->sky.gte;
    project_sky(&gte, &scratch, saved->sky.cell);
    for (int row = 0; row < 25; row++)
        for (int col = 0; col < 7; col++)
            redraw_words((const OT_TYPE *)&scratch.grid[row][col] + 1, 8);
    for (int row = 0; row < 25; row++)
        redraw_words((const OT_TYPE *)&scratch.strip[(saved->sky.cell + row) & 63] + 1, 9);
}

void ship_scene_submit(ShipRenderer *renderer, GridPrimitiveSet *rec,
                       TransformObject *camera, const s16 rotation[3],
                       s32 aspect, s32 depth)
{
    TransformObject saved;
    Gte *gte = renderer->gte;
    ShipOrderingTag *entry = renderer->ot;
    uintptr_t link;
    s32 cell;
    s32 i;
    s32 off;

    frame_clear_red = scene_clear_red;
    frame_clear_green = scene_clear_green;
    frame_clear_blue = scene_clear_blue;
    saved = *camera;
    ship_transform_rotation(camera, rotation[2], rotation[1],
                 rotation[0] & 0x3f);
    ship_scene_scale_transform(gte, camera, aspect, depth);
    const MATRIX *view = (const MATRIX *)camera;
    for (unsigned word = 0; word < 5; ++word)
        gte_write_ctrl(gte, word, ship_matrix_rotation_word(view, word));
    for (unsigned axis = 0; axis < 3; ++axis)
        gte_write_ctrl(gte, 5 + axis, view->t[axis]);
    setaddr(rec->strip_last, rec->strip_first);
    link = entry->tag;
    entry->tag = (uintptr_t)&rec->grid[0][0];
    cell = (rotation[0] + scene_grid_azimuth_offset) >> 6;
    i = cell & 0x3f;
    off = (i + 24) % 64;
    setaddr(&rec->grid[24][6], &rec->strip[i]);
    rec->strip_last = &rec->strip[off];
    rec->strip_first = (POLY_FT4 *)nextPrim(rec->strip_last);
    if (renderer->defer_sky) {
        *renderer->defer_sky = (ShipSkyProjection){ .gte = *gte, .cell = cell, .pending = true };
        /* RTPS replaces MAC/IR/FLAG. The last four vertices also replace
         * every depth and XY FIFO slot the next game draw could observe. */
        for (unsigned i = 0; i < 4; i++) {
            scene_vertex(gte, &scene_sky_vertices[24 + i / 2][8 + i % 2]);
            gte_execute(gte, 0x4a180001);
        }
    } else project_sky(gte, rec, cell);
    setaddr(rec->strip_last, link);
    if (ship_scene_on) {
        const uint64_t start = ship_scene_time();
        record_sky(renderer, rec, view, cell);
        ship_scene_timed(start);
    }
    *camera = saved;
}
