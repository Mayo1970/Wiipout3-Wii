#include "renderer.h"
#include "asset.h"
#include "billboard_shape.h"
#include "wipe/scene.h"
#include "wipe/model_record.h"

#include <string.h>

static uint32_t model_native_word(const uint8_t *p)
{
    uint32_t value;
    memcpy(&value, p, sizeof value);
    return value;
}

static uint16_t model_native_half(const uint8_t *p)
{
    uint16_t value;
    memcpy(&value, p, sizeof value);
    return value;
}

static unsigned model_outside(const ShipRenderer *ctx, int16_t x, int16_t y)
{
    unsigned outside = (x > ctx->width) | ((x < 0) << 1);
    return outside | ((y > ctx->height) << 2) | ((y < 0) << 3);
}

static const uint8_t color_offsets[9] = {0,8,20,8,20,8,16,8,20};

static SceneModelFace model_face(const uint8_t *record, const uint8_t *next, const uint8_t *fade,
                                 const ShipModelSettings *settings)
{
    const unsigned kind = record[0];
    const bool textured = !(kind & 1), gouraud = kind >= 5;
    SceneModelFace face = { .corners = kind == 3 || kind == 4 || kind >= 7 ? 4 : 3,
        .flags = (textured ? SCENE_DRAW_TEXTURED : 0) | (record[1] & 4 ? SCENE_DRAW_SEMI : 0) };
    if (textured) {
        face.clut = ship_asset_u16(record + (kind == 6 ? 10 : 4));
        face.tpage = ship_asset_u16(record + (kind == 6 ? 2 : 6));
    }
    for (unsigned i = 0; i < face.corners; i++) {
        face.indices[i] = record[ship_model_indices[kind] + i];
        if (textured) face.uv[i] = ship_asset_u16(record + (kind == 6 ? 4 : 8) + 2 * i);
        const uint32_t rgb = settings->override_color && !gouraud ? settings->color
            : ship_asset_u32(record + color_offsets[kind] + 4 * (gouraud ? i : 0));
        face.color[i][0] = rgb;
        face.color[i][1] = rgb >> 8;
        face.color[i][2] = rgb >> 16;
    }
    const ShipModelLater *later = settings->later;
    if (!later) return face;
    /* A gouraud face ramps when every corner moves by the same amount. */
    const uint32_t now = face.color[0][0] | (uint32_t)face.color[0][1] << 8 | (uint32_t)face.color[0][2] << 16;
    const uint32_t then = !gouraud && settings->override_color ? later->color
        : next ? ship_asset_u32(next + color_offsets[kind]) | 1u << 24 : 0;
    bool uniform = true;
    for (unsigned k = 1; gouraud && next && k < face.corners; k++) {
        const uint32_t at = ship_asset_u32(next + color_offsets[kind] + 4 * k);
        for (unsigned a = 0; a < 3; a++)
            uniform &= (int)(uint8_t)(at >> 8 * a) - face.color[k][a] ==
                       (int)(uint8_t)(then >> 8 * a) - face.color[0][a];
    }
    if ((then & 1u << 24) && uniform && ((then ^ now) & 0xffffffu)) {
        face.flags |= SCENE_DRAW_RAMP;
        for (unsigned a = 0; a < 3; a++) face.next_rgb[a] = (uint8_t)(then >> 8 * a);
    }
    if (textured && later->done < later->total && (fade ? fade[0] == kind : kind == 2 || kind == 4)) {
        bool shifted = true;
        if (fade) {
            face.next_clut = ship_asset_u16(fade + (kind == 6 ? 10 : 4));
            face.next_tpage = ship_asset_u16(fade + (kind == 6 ? 2 : 6));
            /* Retargeted frames move every corner's UVs by one offset. */
            const uint8_t *uv = record + (kind == 6 ? 4 : 8), *next_uv = fade + (kind == 6 ? 4 : 8);
            face.next_shift[0] = (uint8_t)(next_uv[0] - uv[0]);
            face.next_shift[1] = (uint8_t)(next_uv[1] - uv[1]);
            for (unsigned i = 0; i < 2u * face.corners; i++)
                shifted &= (uint8_t)(next_uv[i] - uv[i]) == face.next_shift[i & 1];
        } else {
            face.next_tpage = later->stamp_tpage;
            face.next_clut = later->stamp_clut;
        }
        if (shifted && (face.next_clut != face.clut || face.next_tpage != face.tpage ||
                        face.next_shift[0] || face.next_shift[1])) {
            face.flags |= SCENE_DRAW_FADE;
            face.done = later->done;
            face.total = later->total;
        }
    }
    return face;
}

void ship_renderer_model_faces(const uint8_t *record, unsigned count, const ShipModelSettings *settings)
{
    const uint8_t *next = settings->later ? settings->later->records : NULL;
    const uint8_t *fade = settings->later ? settings->later->fade : NULL;
    for (unsigned i = 0; i < count; i++) {
        const unsigned kind = record[0];
        if (!kind || kind > 8) break;
        SceneModelFace face = model_face(record, next, fade, settings);
        if (record[1] & 1) face.flags |= SCENE_DRAW_CULL;
        settings->observe(&face, NULL);
        record += ship_model_stride[kind];
        if (next) next += ship_model_stride[kind];
        if (fade) fade += ship_model_stride[kind];
    }
}

int32_t ship_renderer_model(ShipRenderer *ctx, const ShipModel *model,
                            ShipModelVertex *workspace, const ShipModelSettings *settings)
{
    static const uint8_t codes[9] = {0,0x20,0x24,0x28,0x2c,0x30,0x34,0x38,0x3c};
    static const uint8_t lengths[9] = {0,4,7,5,9,6,9,8,12};
    static const size_t sizes[9] = {0,sizeof(POLY_F3),sizeof(POLY_FT3),sizeof(POLY_F4),
        sizeof(POLY_FT4),sizeof(POLY_G3),sizeof(POLY_GT3),sizeof(POLY_G4),sizeof(POLY_GT4)};
    Gte *g = ctx->gte;
    ShipClipInput *clip = ctx->clip;
    if (model->matrix) {
        for (unsigned i = 0; i < 3; ++i) gte_write_ctrl(g, 5 + i, model->matrix->translation[i]);
        for (unsigned i = 0; i < 5; ++i) gte_write_ctrl(g, i, model->matrix->rotation[i]);
    }
    clip->depth_bias = settings->depth_bias;
    clip->mode = settings->track_space ? 0 : 1;
    if (settings->track_space) memcpy(clip->offset, settings->translation, sizeof clip->offset);
    unsigned common = 15;
    const unsigned vertices = (model->vertex_count + 1) & ~1u;
    for (unsigned i = 0; i < vertices; ++i) {
        const int16_t *pair = model->vertices[i / 2];
        int32_t xyz[3] = {pair[(i & 1) ? 4 : 0], pair[(i & 1) ? 5 : 1], pair[(i & 1) ? 3 : 2]};
        if (settings->track_space)
            for (unsigned axis = 0; axis < 3; ++axis)
                xyz[axis] = (int32_t)((uint32_t)xyz[axis] + (uint32_t)settings->translation[axis]) >> 1;
        const int16_t vec[3] = {(int16_t)xyz[0], (int16_t)xyz[1], (int16_t)xyz[2]};
        uint32_t xy, sz;
        /* The last four vertices fill the SXY and SZ FIFOs as they were. */
        if (i + 4 >= vertices || !gte_project(g, vec, &xy, &sz)) {
            gte_write_data(g, 0, (uint16_t)xyz[0] | ((uint32_t)(uint16_t)xyz[1] << 16));
            gte_write_data(g, 1, (uint16_t)xyz[2]);
            gte_execute(g, 0x4a180001u);
            xy = gte_read_data(g, 14);
            sz = gte_read_data(g, 19);
        }
        workspace[i].sx = (int16_t)xy; workspace[i].sy = (int16_t)(xy >> 16);
        const uint32_t depth = sz << settings->track_space;
        if (depth > UINT16_MAX && settings->reject_depth_wrap && i < model->vertex_count)
            return model->primitives[0];
        workspace[i].depth = (uint16_t)depth;
        workspace[i].outside = model_outside(ctx, workspace[i].sx, workspace[i].sy);
        common &= workspace[i].outside;
    }
    const uint8_t *record = model->primitives;
    if (common) return record[0];
    int32_t remaining = model->primitive_count;
    do {
        unsigned kind = record[0], flags = record[1];
        if (!kind || kind > 8) return kind ? (int32_t)kind : -1;
        bool textured = !(kind & 1), gouraud = kind >= 5;
        unsigned corners = kind == 3 || kind == 4 || kind >= 7 ? 4 : 3;
        const uint8_t *indices = record + ship_model_indices[kind];
        ShipModelVertex *v[4];
        unsigned outside = 15;
        bool near = false;
        for (unsigned i = 0; i < corners; ++i) {
            v[i] = &workspace[indices[i]];
            outside &= v[i]->outside;
            near |= v[i]->depth < (settings->track_space ? 1700u : 250u);
        }
        const int16_t xy[3][2] = {{v[0]->sx, v[0]->sy}, {v[1]->sx, v[1]->sy}, {v[2]->sx, v[2]->sy}};
        gte_nclip_screen(g, xy[0], xy[1], xy[2]);
        if (!outside) {
            const uint8_t *before = settings->verify_projection ? ctx->packets : NULL;
            for (unsigned i = 0; i < corners; ++i) g->sz[4 - corners + i] = v[i]->depth;
            if (near) {
                clip->vertices = model->vertices;
                memcpy(clip->indices, indices, 4);
                clip->attributes = textured | (gouraud << 1);
                clip->flags = flags;
                clip->count = corners;
                for (unsigned i = 0; i < (gouraud ? corners : 1); ++i) {
                    uint32_t color = settings->override_color && !gouraud ? settings->color & 0xffffffu :
                        ship_asset_u32(record + color_offsets[kind] + 4 * i);
                    clip->colors[i] = (CVECTOR){color, color >> 8, color >> 16, color >> 24};
                }
                if (textured) {
                    clip->clut = ship_asset_u16(record + (kind == 6 ? 10 : 4));
                    clip->tpage = ship_asset_u16(record + (kind == 6 ? 2 : 6));
                    for (unsigned k = 0; k < 4; ++k)
                        clip->uv[k].packed = ship_asset_u16(record + (kind == 6 ? 4 : 8) + 2 * k);
                }
                ship_renderer_clip(ctx);
            } else {
                bool backface = (flags & 1) && (int32_t)gte_read_data(g, 24) < 0;
                if (!textured || !backface) {
                    gte_average_z(g, corners);
                    if (!backface) {
                        uint8_t *packet = ctx->packets;
                        uint8_t *payload = packet + offsetof(POLY_F3, r0);
                        unsigned word = 0;
                        for (unsigned i = 0; i < corners; ++i) {
                            if (!i || gouraud) {
                                uint32_t color = settings->override_color && !gouraud ? settings->color :
                                    ship_asset_u32(record + color_offsets[kind] + 4 * i);
                                if (!i) color = (color & 0xffffffu) | ((uint32_t)(codes[kind] | ((flags & 4) >> 1)) << 24);
                                ship_asset_put32(payload + 4 * word++, color);
                            }
                            /* Packets are PS1 memory: little-endian words. */
                            ship_asset_put32(payload + 4 * word++,
                                             (uint16_t)v[i]->sx | (uint32_t)(uint16_t)v[i]->sy << 16);
                            if (textured) {
                                ship_asset_put16(payload + 4 * word, ship_asset_u16(record + (kind == 6 ? 4 : 8) + 2 * i));
                                if (i < 2)
                                    ship_asset_put16(payload + 4 * word + 2,
                                                     ship_asset_u16(record + (kind == 6 ? (i ? 2 : 10) : 4 + 2 * i)));
                                ++word;
                            }
                        }
                        ((OT_TYPE *)packet)->len = lengths[kind];
                        ship_renderer_link(&ctx->ot[settings->depth_bias + (gte_read_data(g, 7) >> 6)], packet);
                        ctx->packets += sizes[kind];
                    }
                }
            }
            if (before && before != ctx->packets) {
                const SceneModelFace face = model_face(record, NULL, NULL, settings);
                uint32_t xy[4];
                const uint8_t *at = before + offsetof(POLY_F3, r0);
                for (unsigned i = 0; i < corners; i++) {
                    at += (!i || gouraud) ? 4 : 0;
                    xy[i] = near ? (uint16_t)v[i]->sx | (uint32_t)(uint16_t)v[i]->sy << 16 : ship_asset_u32(at);
                    at += textured ? 8 : 4;
                }
                settings->observe(&face, xy);
            }
        }
        record += ship_model_stride[kind];
    } while (--remaining > 0);
    return 0;
}

void ship_renderer_billboard_view(ShipRenderer *ctx, const int16_t rotation[9],
                                  int32_t aspect, int32_t screen, int32_t distance,
                                  MATRIX *matrix)
{
    for (unsigned row = 0; row < 3; ++row)
        for (unsigned col = 0; col < 3; ++col)
            matrix->m[row][col] = row == 1 ?
                (int32_t)((uint32_t)((int32_t)rotation[row * 3 + col] * (int64_t)aspect)) >> 8 : rotation[row * 3 + col];
    matrix->t[0] = matrix->t[1] = 0;
    matrix->t[2] = distance >> 1;
    gte_write_ctrl(ctx->gte, 26, screen);
    for (unsigned i = 0; i < 5; ++i) gte_write_ctrl(ctx->gte, i, ship_matrix_rotation_word(matrix, i));
    for (unsigned i = 0; i < 3; ++i) {
        gte_write_ctrl(ctx->gte, 5 + i, matrix->t[i]);
        gte_write_ctrl(ctx->gte, 13 + i, gte_read_ctrl(ctx->gte, 5 + i));
    }
}

int32_t ship_renderer_billboards(ShipRenderer *ctx, const void *records,
                                 size_t stride, unsigned count, int32_t angle,
                                 int32_t aspect, ShipBillboardProjection output[49])
{
    Gte *g = ctx->gte;
    const uint8_t *record = records;
    gte_write_data(g, 0, 0); gte_write_data(g, 1, 0);
    unsigned accepted = 0;
    for (unsigned index = 0; index < count; ++index, record += stride) {
        if (!(model_native_half(record + 16) & 0x8000)) {
            continue;
        }
        int32_t xyz[3];
        bool fits = true;
        for (unsigned axis = 0; axis < 3; ++axis) {
            xyz[axis] = (int32_t)(model_native_word(record + axis * 4) + (uint32_t)ctx->translation[axis]);
            /* The signed-16 range is checked after the implicit /2:
             * the assembly accepts upper halves 0 and -1 here. */
            fits &= xyz[axis] >= -65536 && xyz[axis] <= 65535;
        }
        if (!fits) {
            continue;
        }
        for (unsigned axis = 0; axis < 3; ++axis) gte_write_data(g, 9 + axis, xyz[axis] >> 1);
        gte_execute(g, 0x4a49a012u);
        int32_t x = (int32_t)gte_read_data(g, 9), y = (int32_t)gte_read_data(g, 10), z = (int32_t)gte_read_data(g, 11);
        if (z < 125) {
            continue;
        }
        const int32_t rotation = (int32_t)((uint32_t)(int32_t)(int16_t)model_native_half(record + 18) + (uint32_t)angle);
        int32_t offsets[4][2];
        ship_billboard_shape(model_native_half(record + 12), model_native_half(record + 14), rotation, aspect, offsets);
        unsigned common = 15;
        for (unsigned i = 0; i < 4; ++i) {
            gte_write_ctrl(g, 5, (uint32_t)x + (uint32_t)offsets[i][0]);
            gte_write_ctrl(g, 6, (uint32_t)y + (uint32_t)offsets[i][1]);
            gte_write_ctrl(g, 7, z);
            gte_execute(g, 0x4a180001u);
            uint32_t xy = gte_read_data(g, 14);
            output[accepted].sxy[i] = xy;
            common &= model_outside(ctx, (int16_t)xy, (int16_t)(xy >> 16));
        }
        output[accepted].index = index;
        output[accepted].depth = gte_read_data(g, 19) >> 5;
        if (common) continue;
        if (++accepted > 48) return -1;
    }
    return accepted;
}
