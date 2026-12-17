#ifndef SHIP_EFFECTS_INTERNAL_H
#define SHIP_EFFECTS_INTERNAL_H
#include "effects.h"
#include "asset.h"
#include <string.h>

#include "gte_native.h"
#include "scene_effect.h"

void ship_full_particles(ShipEffects *);
void ship_full_trails(ShipEffects *, const ShipDebrisEffects *);

static inline void ship_effect_translation(ShipEffects *ctx)
{
    const ViewObject *camera = ctx->camera->object;
    ctx->scratch[0] = camera->x;
    ctx->scratch[1] = camera->y;
    ctx->scratch[2] = camera->z;
}

static inline void ship_effect_camera(ShipEffects *ctx)
{
    ship_effect_translation(ctx);
    for (unsigned i = 21; i < 24; ++i)
        gte_write_ctrl(ctx->renderer->gte, i, 0);
}

static inline void ship_effect_screen(ShipEffects *ctx)
{
    Gte *g = ctx->renderer->gte;
    ctx->scratch[3] = gte_read_data(g, 14);
    ctx->scratch[4] = gte_read_data(g, 19);
}

/* Returns the first axis out of 16-bit range, or 3 once projected. */
static inline unsigned ship_effect_project_axis(ShipEffects *ctx, const uint32_t position[3])
{
    int32_t v[3];
    for (unsigned i = 0; i < 3; ++i) {
        v[i] = (int32_t)(position[i] + ctx->scratch[i]);
        if ((uint32_t)((v[i] >> 15) + 1) >= 2)
            return i;
    }
    Gte *g = ctx->renderer->gte;
    ship_gte_vector(g, 0, v[0], v[1], v[2]);
    gte_execute(g, 0x4a180001);
    ship_effect_screen(ctx);
    return 3;
}

static inline bool ship_effect_project(ShipEffects *ctx, const uint32_t position[3])
{
    return ship_effect_project_axis(ctx, position) == 3;
}

static inline uint32_t ship_effect_fade(Gte *g, uint32_t color, int32_t fade)
{
    gte_write_data(g, 6, color);
    gte_write_data(g, 8, fade);
    gte_execute(g, 0x4a780010);
    return gte_read_data(g, 22);
}

static inline void ship_effect_four(ShipEffects *ctx, const int32_t points[4][3])
{
    Gte *g = ctx->renderer->gte;
    const uint32_t offset[3] = {ctx->scratch[0], ctx->scratch[1], ctx->scratch[2]};
    uint32_t xy[4];
    ship_gte_four(g, points, points + 2, offset, xy);
    for (unsigned k = 0; k < 4; ++k) ctx->scratch[7 + k] = xy[k];
    ctx->scratch[11] = gte_read_data(g, 19);
    ctx->scratch[12] = gte_read_ctrl(g, 31);
}

static inline void ship_effect_uv(POLY_FT4 *out, const POLY_FT4 *source)
{
    memcpy(PSYZ_PRIM_AT(out, u0), PSYZ_PRIM_AT(source, u0), 4);
    memcpy(PSYZ_PRIM_AT(out, u1), PSYZ_PRIM_AT(source, u1), 4);
    memcpy(PSYZ_PRIM_AT(out, u2), PSYZ_PRIM_AT(source, u2), 4);
    memcpy(PSYZ_PRIM_AT(out, u3), PSYZ_PRIM_AT(source, u3), 4);
}

static inline void ship_effect_texture(POLY_FT4 *out, const QuadTextureResource *texture, int blend)
{
    out->tpage =
        getTPage(texture->header.component_0_or_depth, blend, texture->pixel_x, texture->pixel_y);
    out->clut = getClut(texture->palette_x, texture->palette_y);
    out->u0 = texture->u_top_left[0];
    out->v0 = texture->v_top_left[0];
    out->u1 = texture->u_top_right[0];
    out->v1 = texture->v_top_right[0];
    out->u2 = texture->u_bottom_left[0];
    out->v2 = texture->v_bottom_left[0];
    out->u3 = texture->u_bottom_right[0];
    out->v3 = texture->v_bottom_right[0];
}
#endif