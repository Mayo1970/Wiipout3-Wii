/* Derived from ag3-decomp; game-code notice: src/game/UPSTREAM_NOTICE. */
#include "effects_internal.h"
#include "backdrop_storage.h"

void ship_effect_backdrop_quads(ShipEffects *ctx, const ShipBackdropEffects *state)
{
    ship_effect_camera(ctx);
    Gte *g = ctx->renderer->gte;
    POLY_G4 *poly = state->quads;
    const uint32_t colors[2] = {0x401010, 0xc04040};
    for (int32_t i = 0; i < state->state->group_count; ++i) {
        if (!state->state->flags[i])
            continue;
        for (int32_t j = 0; j < state->state->object_count; ++j) {
            const BackdropObject *object = &state->state->objects[i][j];
            int32_t points[4][3] = {{object->start.vx, object->start.vy, object->start.vz},
                                    {object->end.vx, object->end.vy, object->end.vz},
                                    {object->p0.vx, object->p0.vy, object->p0.vz},
                                    {object->p1.vx, object->p1.vy, object->p1.vz}};
            ctx->scratch[3] = object->flag_50;
            ctx->scratch[4] = 4096 - ((uint32_t)object->fade << 8);
            ctx->scratch[5] = object->flag_54;
            ctx->scratch[6] = ctx->scratch[4];
            ship_effect_four(ctx, points);
            /* Retail tests the signed first packed XY, not depth. */
            const bool classic = (int32_t)ctx->scratch[7] > 0;
            if (!classic && !ship_scene_on) continue;
            uint32_t color = ship_effect_fade(g, colors[ctx->scratch[3]], ctx->scratch[4]);
            setRGB0(poly, color, color >> 8, color >> 16);
            color = ship_effect_fade(g, colors[ctx->scratch[5]], ctx->scratch[6]);
            poly->r1 = color;
            poly->g1 = color >> 8;
            poly->b1 = color >> 16;
            poly->pad1 = color >> 24;
            setlen(poly, 8);
            setcode(poly, 0x3a);
            poly->x0 = ctx->scratch[7];
            poly->y0 = ctx->scratch[7] >> 16;
            poly->x1 = ctx->scratch[8];
            poly->y1 = ctx->scratch[8] >> 16;
            poly->x2 = ctx->scratch[9];
            poly->y2 = ctx->scratch[9] >> 16;
            poly->x3 = ctx->scratch[10];
            poly->y3 = ctx->scratch[10] >> 16;
            if (ship_scene_on && !ship_scene_classic) {
                SceneEffect draw = { .kind = SCENE_EFFECT_POLY, .corners = 4,
                    .flags = SCENE_DRAW_SEMI, .tpage = 1u << 5 };
                if (state->lifetimes)
                    draw.motion_key = SCENE_EFFECT_KEY_WATER | (uint32_t)(i * 9 + j) << 16 |
                                      state->lifetimes->objects[i][j];
                for (unsigned k = 0; k < 4; k++)
                    for (unsigned a = 0; a < 3; a++) draw.xyz[k][a] = (uint32_t)points[k][a] + ctx->scratch[a];
                ship_scene_effect_rgb(&draw, 0, ship_asset_u32(PSYZ_PRIM_AT(poly, r0)));
                ship_scene_effect_rgb(&draw, 1, color);
                ship_scene_effect_rgb(&draw, 2, ship_asset_u32(PSYZ_PRIM_AT(poly, r2)));
                ship_scene_effect_rgb(&draw, 3, ship_asset_u32(PSYZ_PRIM_AT(poly, r3)));
                ship_scene_effect_gte(g, &draw, classic ? ship_effect_scratch(ctx, 7).w : NULL, "backdrop ribbon");
            }
            if (classic) ship_renderer_link(ctx->renderer->ot + (ctx->scratch[11] >> 6), poly++);
        }
    }
}
