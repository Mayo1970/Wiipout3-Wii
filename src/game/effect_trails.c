/* Derived from ag3-decomp; game-code notice: src/game/UPSTREAM_NOTICE. */
#include "effects_internal.h"

static void draw_trails(ShipEffects *ctx, const ShipDebrisEffects *state, uint32_t pool)
{
    if (!pool) ship_effect_camera(ctx);
    LINE_G4 *line = pool ? NULL : state->trail_lines + state->buffer * state->trails.mask;
    for (int32_t i = 0; i < state->trails.mask - 1; ++i) {
        const DebrisRecord *record = &state->trails.records[i * 2];
        if (!record->lifecycle[0])
            continue;
        int32_t points[4][3];
        for (unsigned a = 0; a < 3; ++a) {
            points[0][a] = record->position[a];
            points[1][a] = record->velocity[a];
            points[2][a] = record[1].position[a];
            points[3][a] = record[1].velocity[a];
        }
        ctx->scratch[3] = ship_asset_u32(record->head_rgb);
        ctx->scratch[4] = ship_asset_u32(record->tail_rgb);
        ctx->scratch[5] = ship_asset_u32(record[1].head_rgb);
        ctx->scratch[6] = ship_asset_u32(record[1].tail_rgb);
        if (!pool) ship_effect_four(ctx, points);
        if (ship_scene_on) {
            SceneEffect draw = { .kind = SCENE_EFFECT_LINE, .corners = 4, .flags = SCENE_DRAW_SEMI };
            draw.motion_key = SCENE_EFFECT_KEY_DEBRIS | pool | (1u << 23) |
                              (uint32_t)i << 16 | state->trails.lifetimes[i];
            for (unsigned k = 0; k < 4; k++) {
                for (unsigned a = 0; a < 3; a++) draw.xyz[k][a] = (uint32_t)points[k][a] + ctx->scratch[a];
                ship_scene_effect_rgb(&draw, k, ctx->scratch[3 + k]);
            }
            ship_scene_effect_gte(ctx->renderer->gte, &draw,
                pool || (ctx->scratch[12] & 0x80460000u) ? NULL : ship_effect_scratch(ctx, 7).w, "debris trail");
        }
        if (pool) continue;
        if (ctx->scratch[12] & 0x80460000u)
            continue;
        ship_asset_put32(PSYZ_PRIM_AT(line, r0), ctx->scratch[3]);
        ship_asset_put32(PSYZ_PRIM_AT(line, r1), ctx->scratch[4]);
        ship_asset_put32(PSYZ_PRIM_AT(line, r2), ctx->scratch[5]);
        ship_asset_put32(PSYZ_PRIM_AT(line, r3), ctx->scratch[6]);
        line->x0 = ctx->scratch[7];
        line->y0 = ctx->scratch[7] >> 16;
        line->x1 = ctx->scratch[8];
        line->y1 = ctx->scratch[8] >> 16;
        line->x2 = ctx->scratch[9];
        line->y2 = ctx->scratch[9] >> 16;
        line->x3 = ctx->scratch[10];
        line->y3 = ctx->scratch[10] >> 16;
        setlen(line, 9);
        setcode(line, 0x5e);
        line->p2 = 0;
        line->p3 = 0;
        line->pad = 0x55555555;
        ship_renderer_link(ctx->renderer->ot + (ctx->scratch[11] >> 6) + 5, line);
        ++line;
    }
}

void ship_effect_trails(ShipEffects *ctx, const ShipDebrisEffects *state)
{
    draw_trails(ctx, state, 0);
}

void ship_full_trails(ShipEffects *ctx, const ShipDebrisEffects *state)
{
    draw_trails(ctx, state, SCENE_EFFECT_PRIVATE);
}
