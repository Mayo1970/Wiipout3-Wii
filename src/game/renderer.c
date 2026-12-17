#include "renderer.h"
#include "asset.h"

#include <string.h>

/* Fixed-width geometry stays separate from native packet/asset pointers.
 * Arithmetic right shifts deliberately retain the original floor rounding. */
static void project_track(ShipRenderer *ctx, ShipTrackVertex *v)
{
    Gte *g = ctx->gte;
    gte_write_data(g, 0, (uint16_t)v->x | ((uint32_t)(uint16_t)v->y << 16));
    gte_write_data(g, 1, (uint16_t)v->z);
    gte_execute(g, 0x4a180001u);
    uint32_t xy = gte_read_data(g, 14);
    v->sx = (int16_t)xy; v->sy = (int16_t)(xy >> 16);
    v->depth = (uint16_t)gte_read_data(g, 19);
    v->outside = (int16_t)((v->sx > ctx->width) | ((v->sx < 0) << 1) |
                           ((v->sy > ctx->height) << 2) | ((v->sy < 0) << 3));
}

/* 801704f0: four edge midpoints and the centre. The centre is the average
 * of two already-rounded edge midpoints, not the average of all corners. */
static void subdivide_track(ShipRenderer *ctx, ShipTrackVertex *out,
                            const ShipTrackVertex *const corner[4])
{
    for (unsigned axis = 0; axis < 3; ++axis) {
        int a, b, c, d;
        if (axis == 0) { a = corner[0]->x; b = corner[1]->x; c = corner[2]->x; d = corner[3]->x; }
        else if (axis == 1) { a = corner[0]->y; b = corner[1]->y; c = corner[2]->y; d = corner[3]->y; }
        else { a = corner[0]->z; b = corner[1]->z; c = corner[2]->z; d = corner[3]->z; }
        int16_t value[5] = { (a + b) >> 1, (a + c) >> 1, (b + d) >> 1,
                             (c + d) >> 1, (((a + c) >> 1) + ((b + d) >> 1)) >> 1 };
        for (unsigned i = 0; i < 5; ++i) {
            if (axis == 0) out[i].x = value[i];
            else if (axis == 1) out[i].y = value[i];
            else out[i].z = value[i];
        }
    }
    for (unsigned i = 0; i < 5; ++i) project_track(ctx, &out[i]);
}

static void emit_track(ShipRenderer *ctx, const ShipTrackFace *face,
                       const ShipTrackVertex *const corner[4],
                       const uint8_t *material, unsigned fragment,
                       ShipTrackVertex *temporary)
{
    if (corner[0]->outside & corner[1]->outside & corner[2]->outside & corner[3]->outside)
        return;
    unsigned depth = 0;
    bool near = false;
    for (unsigned i = 0; i < 4; ++i) {
        depth += corner[i]->depth;
        near |= corner[i]->depth < 125;
    }
    uint16_t uv[6];
    for (unsigned i = 0; i < 6; ++i) uv[i] = ship_asset_u16(material + i * 2);
    if (near) {
        /* 80170b5c: the C clipper consumes model coordinates, not the
         * projected corners. It also retains its own depth calculation. */
        ShipClipInput *c = ctx->clip;
        c->flags = 1;
        c->tpage = uv[0]; c->clut = uv[1];
        c->attributes = 5;
        memcpy(&c->colors[0], face->color, sizeof c->colors[0]);
        for (unsigned i = 0; i < 4; ++i) {
            c->uv[i].packed = uv[i + 2];
            c->x[i] = corner[i]->x; c->y[i] = corner[i]->y; c->z[i] = corner[i]->z;
        }
        c->count = 4;
        ship_renderer_clip(ctx);
        return;
    }
    /* Distant strips can project beyond the frame's 1074 tags. Keep the
     * packet sequence for projection witnesses, but don't link those faces. */
    const unsigned index = 15 + (depth >> 7);
    ShipOrderingTag *bucket = index < 1074 ? &ctx->ot[index] : NULL;
    if (!fragment) {
        POLY_FT4 *p = ctx->quads++;
        memcpy(PSYZ_PRIM_AT(p, r0), face->color, 3);
        p->x0 = corner[0]->sx; p->y0 = corner[0]->sy;
        p->x1 = corner[1]->sx; p->y1 = corner[1]->sy;
        p->x2 = corner[2]->sx; p->y2 = corner[2]->sy;
        p->x3 = corner[3]->sx; p->y3 = corner[3]->sy;
        p->tpage = uv[0]; p->clut = uv[1];
        psyz_prim_put16(PSYZ_PRIM_AT(p, u0), uv[2]); psyz_prim_put16(PSYZ_PRIM_AT(p, u1), uv[3]);
        psyz_prim_put16(PSYZ_PRIM_AT(p, u2), uv[4]); psyz_prim_put16(PSYZ_PRIM_AT(p, u3), uv[5]);
        if (bucket) ship_renderer_link(bucket, p);
        return;
    }
    /* 8016fd34 splits edge 2--3; 8016fefc splits edge 0--1.
     * Only XYZ and SXY are written to this temporary, unlike 801704f0. */
    unsigned a = fragment == 1 ? 2 : 0, b = a + 1;
    temporary->x = (corner[a]->x + corner[b]->x) >> 1;
    temporary->y = (corner[a]->y + corner[b]->y) >> 1;
    temporary->z = (corner[a]->z + corner[b]->z) >> 1;
    gte_write_data(ctx->gte, 0, (uint16_t)temporary->x |
                   ((uint32_t)(uint16_t)temporary->y << 16));
    gte_write_data(ctx->gte, 1, (uint16_t)temporary->z);
    gte_execute(ctx->gte, 0x4a180001u);
    uint32_t xy = gte_read_data(ctx->gte, 14);
    temporary->sx = (int16_t)xy; temporary->sy = (int16_t)(xy >> 16);
    unsigned u = ((uv[a + 2] & 255u) + (uv[b + 2] & 255u)) >> 1;
    unsigned v = ((uv[a + 2] >> 8) + (uv[b + 2] >> 8)) >> 1;
    const ShipTrackVertex *vertices[5] = {corner[0], corner[1], corner[2], corner[3], temporary};
    uint16_t texcoords[5] = {uv[2], uv[3], uv[4], uv[5], (uint16_t)(u | (v << 8))};
    static const uint8_t order[2][3][3] = {
        {{2, 0, 4}, {4, 0, 1}, {4, 1, 3}},
        {{0, 4, 2}, {4, 1, 3}, {2, 4, 3}}
    };
    for (unsigned i = 0; i < 3; ++i) {
        POLY_FT3 *p = ctx->split++;
        unsigned i0 = order[fragment - 1][i][0];
        unsigned i1 = order[fragment - 1][i][1];
        unsigned i2 = order[fragment - 1][i][2];
        memcpy(PSYZ_PRIM_AT(p, r0), face->color, 3);
        p->x0 = vertices[i0]->sx; p->y0 = vertices[i0]->sy;
        p->x1 = vertices[i1]->sx; p->y1 = vertices[i1]->sy;
        p->x2 = vertices[i2]->sx; p->y2 = vertices[i2]->sy;
        p->tpage = uv[0]; p->clut = uv[1];
        psyz_prim_put16(PSYZ_PRIM_AT(p, u0), texcoords[i0]);
        psyz_prim_put16(PSYZ_PRIM_AT(p, u1), texcoords[i1]);
        psyz_prim_put16(PSYZ_PRIM_AT(p, u2), texcoords[i2]);
        if (bucket) ship_renderer_link(bucket, p);
    }
}

bool ship_renderer_track(ShipRenderer *ctx, const ShipTrackPoint *points,
                         const ShipTrackFace *faces, unsigned first,
                         unsigned face_count, unsigned selector,
                         const uint8_t *texture_table)
{
    ShipTrackVertex *work = ctx->track_workspace;
    const ShipTrackFace *strip = &faces[first];
    unsigned common = 15;
    ctx->clip->mode = 2;
    ctx->clip->depth_bias = 15;
    /* 80170254 projects the first face's trailing pair, then every face's
     * leading pair. Preserve this sequence: the GTE FIFOs are observable. */
    for (unsigned i = 0; i < 2 + face_count * 2; ++i) {
        unsigned index = i < 2 ? (unsigned)strip[0].point[3 - i]
                               : (unsigned)strip[(i - 2) / 2].point[(i - 2) & 1];
        const ShipTrackPoint *p = &points[index];
        work[i].x = (int16_t)((int32_t)((uint32_t)p->x + (uint32_t)ctx->translation[0]) >> 1);
        work[i].y = (int16_t)((int32_t)((uint32_t)p->y + (uint32_t)ctx->translation[1]) >> 1);
        work[i].z = (int16_t)((int32_t)((uint32_t)p->z + (uint32_t)ctx->translation[2]) >> 1);
        project_track(ctx, &work[i]);
        common &= (unsigned)work[i].outside;
    }
    if (common) return false;
    ShipTrackVertex *mid = &work[2 + face_count * 2];
    unsigned fragments[4] = {0, 0, 0, 0};
    if (selector == 4) fragments[1] = 1;
    if (selector == 5) fragments[0] = 2;
    if (selector == 6) fragments[0] = 1;
    if (selector == 7) fragments[0] = 2;
    unsigned level = selector == 3 ? 2 : (selector == 2 || selector == 4 || selector == 5);
    static const uint8_t child[4][4] = {{0, 4, 5, 8}, {4, 1, 8, 6},
                                       {5, 8, 2, 7}, {8, 6, 7, 3}};
    for (unsigned face = 0; face < face_count; ++face) {
        const ShipTrackFace *f = &strip[face];
        const ShipTrackVertex *corner[4] = {&work[face * 2], &work[face * 2 + 2],
                                           &work[face * 2 + 1], &work[face * 2 + 3]};
        const uint8_t *material = texture_table + f->texture * 504 + ((f->flags & 4) ? 252 : 0);
        if (!level) {
            emit_track(ctx, f, corner, material, fragments[0], mid);
            continue;
        }
        if (corner[0]->outside & corner[1]->outside & corner[2]->outside & corner[3]->outside)
            continue;
        subdivide_track(ctx, mid, corner);
        const ShipTrackVertex *parent[9] = {corner[0], corner[1], corner[2], corner[3],
                                           &mid[0], &mid[1], &mid[2], &mid[3], &mid[4]};
        for (unsigned quadrant = 0; quadrant < 4; ++quadrant) {
            const ShipTrackVertex *q[4];
            for (unsigned i = 0; i < 4; ++i) q[i] = parent[child[quadrant][i]];
            if (level == 1) {
                emit_track(ctx, f, q, material + 12 + quadrant * 12,
                            fragments[quadrant / 2], mid + 5);
                continue;
            }
            if (q[0]->outside & q[1]->outside & q[2]->outside & q[3]->outside)
                continue;
            subdivide_track(ctx, mid + 5, q);
            const ShipTrackVertex *nested[9] = {q[0], q[1], q[2], q[3],
                &mid[5], &mid[6], &mid[7], &mid[8], &mid[9]};
            for (unsigned sub = 0; sub < 4; ++sub) {
                const ShipTrackVertex *s[4];
                for (unsigned i = 0; i < 4; ++i) s[i] = nested[child[sub][i]];
                unsigned tile = (quadrant / 2) * 8 + (quadrant % 2) * 2 + (sub / 2) * 4 + sub % 2;
                emit_track(ctx, f, s, material + 60 + tile * 12,
                            fragments[(quadrant / 2) * 2 + sub / 2], mid + 10);
            }
        }
    }
    return true;
}

static void emit_triangle(ShipRenderer *ctx, const ShipTriangleVertex *const v[3],
                          ShipOrderingTag *bucket, unsigned flags, uint32_t texture)
{
    switch (flags >> 6) {
    case 0: {
        POLY_F3 *p = (POLY_F3 *)ctx->packets;
        memcpy(PSYZ_PRIM_AT(p, r0), &ctx->triangle_workspace->vertex[0].color, 4);
        psyz_prim_put32(PSYZ_PRIM_AT(p, x0), v[0]->sxy); psyz_prim_put32(PSYZ_PRIM_AT(p, x1), v[1]->sxy); psyz_prim_put32(PSYZ_PRIM_AT(p, x2), v[2]->sxy);
        setPolyF3(p);
        if (flags & 4) { setSemiTrans(p, 1); }
        ship_renderer_link(bucket, p);
        ctx->packets += sizeof *p;
        break;
    }
    case 1: {
        POLY_FT3 *p = (POLY_FT3 *)ctx->packets;
        p->tpage = (uint16_t)texture; p->clut = (uint16_t)(texture >> 16);
        psyz_prim_put16(PSYZ_PRIM_AT(p, u0), v[0]->uv); psyz_prim_put16(PSYZ_PRIM_AT(p, u1), v[1]->uv); psyz_prim_put16(PSYZ_PRIM_AT(p, u2), v[2]->uv);
        memcpy(PSYZ_PRIM_AT(p, r0), &ctx->triangle_workspace->vertex[0].color, 4);
        psyz_prim_put32(PSYZ_PRIM_AT(p, x0), v[0]->sxy); psyz_prim_put32(PSYZ_PRIM_AT(p, x1), v[1]->sxy); psyz_prim_put32(PSYZ_PRIM_AT(p, x2), v[2]->sxy);
        setPolyFT3(p);
        if (flags & 4) { setSemiTrans(p, 1); }
        ship_renderer_link(bucket, p);
        ctx->packets += sizeof *p;
        break;
    }
    case 2: {
        POLY_G3 *p = (POLY_G3 *)ctx->packets;
        memcpy(PSYZ_PRIM_AT(p, r0), &v[0]->color, 4); memcpy(PSYZ_PRIM_AT(p, r1), &v[1]->color, 4); memcpy(PSYZ_PRIM_AT(p, r2), &v[2]->color, 4);
        psyz_prim_put32(PSYZ_PRIM_AT(p, x0), v[0]->sxy); psyz_prim_put32(PSYZ_PRIM_AT(p, x1), v[1]->sxy); psyz_prim_put32(PSYZ_PRIM_AT(p, x2), v[2]->sxy);
        setPolyG3(p);
        if (flags & 4) { setSemiTrans(p, 1); }
        ship_renderer_link(bucket, p);
        ctx->packets += sizeof *p;
        break;
    }
    case 3: {
        POLY_GT3 *p = (POLY_GT3 *)ctx->packets;
        p->tpage = (uint16_t)texture; p->clut = (uint16_t)(texture >> 16);
        psyz_prim_put16(PSYZ_PRIM_AT(p, u0), v[0]->uv); psyz_prim_put16(PSYZ_PRIM_AT(p, u1), v[1]->uv); psyz_prim_put16(PSYZ_PRIM_AT(p, u2), v[2]->uv);
        memcpy(PSYZ_PRIM_AT(p, r0), &v[0]->color, 4); memcpy(PSYZ_PRIM_AT(p, r1), &v[1]->color, 4); memcpy(PSYZ_PRIM_AT(p, r2), &v[2]->color, 4);
        psyz_prim_put32(PSYZ_PRIM_AT(p, x0), v[0]->sxy); psyz_prim_put32(PSYZ_PRIM_AT(p, x1), v[1]->sxy); psyz_prim_put32(PSYZ_PRIM_AT(p, x2), v[2]->sxy);
        setPolyGT3(p);
        if (flags & 4) { setSemiTrans(p, 1); }
        ship_renderer_link(bucket, p);
        ctx->packets += sizeof *p;
        break;
    }
    }
}

void ship_renderer_triangle(ShipRenderer *ctx, const ShipRenderTriangle *triangle,
                            unsigned selector)
{
    ShipTriangleWorkspace *work = ctx->triangle_workspace;
    ShipTriangleVertex *v = work->vertex;
    Gte *g = ctx->gte;
    unsigned material = triangle->flags >> 6;
    for (unsigned i = 0; i < 3; ++i) {
        const ShipTrackPoint *p = triangle->point[i];
        v[i].x = (int16_t)((int32_t)((uint32_t)p->x + (uint32_t)ctx->translation[0]) >> 1);
        v[i].y = (int16_t)((int32_t)((uint32_t)p->y + (uint32_t)ctx->translation[1]) >> 1);
        v[i].z = (int16_t)((int32_t)((uint32_t)p->z + (uint32_t)ctx->translation[2]) >> 1);
        if (i == 0 || material >= 2) memcpy(&v[i].color, &triangle->color[i], 3);
        if (material & 1) v[i].uv = triangle->uv[i];
    }
    if (!triangle->visible) return;
    for (unsigned i = 0; i < 3; ++i) {
        gte_write_data(g, i * 2, (uint16_t)v[i].x | ((uint32_t)(uint16_t)v[i].y << 16));
        gte_write_data(g, i * 2 + 1, (uint16_t)v[i].z);
    }
    gte_execute(g, 0x4a280030u);
    int x = (v[0].x + v[1].x) >> 1;
    int y = (v[0].y + v[1].y) >> 1;
    int z = (v[0].z + v[1].z) >> 1;
    v[3].x = x; v[3].y = y; v[3].z = z;
    v[4].x = (v[0].x + x) >> 1; v[4].y = (v[0].y + y) >> 1; v[4].z = (v[0].z + z) >> 1;
    v[5].x = (v[1].x + x) >> 1; v[5].y = (v[1].y + y) >> 1; v[5].z = (v[1].z + z) >> 1;
    gte_execute(g, 0x4b58002du);
    unsigned depth = gte_read_data(g, 7) >> 5;
    v[0].sxy = gte_read_data(g, 12); v[1].sxy = gte_read_data(g, 13);
    gte_execute(g, 0x4b400006u);
    v[2].sxy = gte_read_data(g, 14);
    if (!depth) return;
    bool direct = depth >= 26;
    if (direct && (triangle->flags & 1) && (int32_t)gte_read_data(g, 24) < 0) return;
    unsigned level = work->subdivision[(selector << 2) | ((triangle->flags >> 4) & 3)];
    /* Even the non-subdivided path loads V0 with the midpoint. */
    gte_write_data(g, 0, (uint16_t)v[3].x | ((uint32_t)(uint16_t)v[3].y << 16));
    gte_write_data(g, 1, (uint16_t)v[3].z);
    if (level) {
        for (unsigned i = 1; i < 3; ++i) {
            gte_write_data(g, i * 2, (uint16_t)v[i + 3].x | ((uint32_t)(uint16_t)v[i + 3].y << 16));
            gte_write_data(g, i * 2 + 1, (uint16_t)v[i + 3].z);
        }
        gte_execute(g, 0x4a280030u);
        /* The assembly interpolates stale colour/UV fields too, including
         * untextured/flat materials. Keep those workspace writes exact. */
        for (unsigned component = 0; component < 5; ++component) {
            uint8_t *a = (uint8_t *)&v[0].color;
            uint8_t *b = (uint8_t *)&v[1].color;
            unsigned offset = component < 3 ? component : component + 1;
            int midpoint = (a[offset] + b[offset]) >> 1;
            ((uint8_t *)&v[3].color)[offset] = (uint8_t)midpoint;
            ((uint8_t *)&v[4].color)[offset] = (uint8_t)((a[offset] + midpoint) >> 1);
            ((uint8_t *)&v[5].color)[offset] = (uint8_t)((b[offset] + midpoint) >> 1);
        }
        for (unsigned i = 0; i < 3; ++i) v[i + 3].sxy = gte_read_data(g, 12 + i);
    }
    const uint8_t *indices = work->indices + level * 12;
    for (unsigned i = 0; i < (1u << level); ++i, indices += 3) {
        const ShipTriangleVertex *vertices[3] = {&v[indices[0]], &v[indices[1]], &v[indices[2]]};
        if (direct) {
            emit_triangle(ctx, vertices, &ctx->ot[depth + 20], triangle->flags, triangle->texture);
        } else {
            ShipClipInput *c = ctx->clip;
            c->flags = triangle->flags;
            uint32_t texture = (material & 1) ? triangle->texture : UINT32_MAX;
            c->tpage = (uint16_t)texture; c->clut = (uint16_t)(texture >> 16);
            c->attributes = (uint8_t)(4 | material);
            if (material < 2) c->colors[0] = v[0].color;
            for (unsigned j = 0; j < 3; ++j) {
                if (material >= 2) c->colors[j] = vertices[j]->color;
                if (material & 1) c->uv[j].packed = vertices[j]->uv;
                c->x[j] = vertices[j]->x; c->y[j] = vertices[j]->y; c->z[j] = vertices[j]->z;
            }
            ship_renderer_clip(ctx);
        }
    }
}
