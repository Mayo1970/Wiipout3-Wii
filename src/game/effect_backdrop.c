/* Derived from ag3-decomp; game-code notice: src/game/UPSTREAM_NOTICE. */
#include "effects_internal.h"
#include "backdrop_storage.h"

void ship_effect_backdrop(ShipEffects *ctx, const ShipBackdropEffects *state)
{
    ship_effect_camera(ctx);
    Gte *g = ctx->renderer->gte;
    TILE *tile = state->tiles + state->tile_offset;
    for (int32_t i = 0; i < state->state->group_count; ++i) {
        if (!state->state->flags[i])
            continue;
        for (int32_t j = 0; j < state->state->sprite_count - 3; j += 3) {
            for (unsigned k = 0; k < 3; ++k) {
                const BackdropSprite *sprite = &state->state->sprites[i][j + k];
                ship_gte_vector(g, k, (uint32_t)sprite->x + ctx->scratch[0],
                                   (uint32_t)sprite->y + ctx->scratch[1],
                                   (uint32_t)sprite->z + ctx->scratch[2]);
            }
            gte_execute(g, 0x4a280030);
            for (unsigned k = 0; k < 3; ++k)
                ctx->scratch[3 + k] = gte_read_data(g, 12 + k);
            ctx->scratch[6] = gte_read_data(g, 19);
            const bool classic = (int32_t)ctx->scratch[6] > 0;
            if (!classic && !ship_scene_on) continue;
            for (unsigned k = 0; k < 3; ++k) {
                if (classic) {
                    tile[k].x0 = ctx->scratch[3 + k];
                    tile[k].y0 = ctx->scratch[3 + k] >> 16;
                    ship_renderer_link(ctx->renderer->ot + (ctx->scratch[6] >> 6), &tile[k]);
                }
                if (ship_scene_on && !ship_scene_classic) {
                    const BackdropSprite *sprite = &state->state->sprites[i][j + k];
                    const int32_t anchor[3] = { (uint32_t)sprite->x + ctx->scratch[0],
                        (uint32_t)sprite->y + ctx->scratch[1], (uint32_t)sprite->z + ctx->scratch[2] };
                    const unsigned slot = i * state->state->sprite_count + j + k;
                    /* Packet banks have different random sizes and colours;
                     * pick one style per droplet rather than per packet. */
                    const TILE *style = &state->tiles[slot];
                    SceneEffect draw = ship_scene_effect_rect(anchor, 0, 0, style->w, style->h);
                    draw.flags = SCENE_DRAW_SEMI;
                    draw.tpage = 1u << 5;
                    if (state->lifetimes)
                        draw.motion_key = SCENE_EFFECT_KEY_SPRAY | (uint32_t)slot << 16 |
                                          state->lifetimes->sprites[i][j + k];
                    ship_scene_effect_flat(&draw, style->r0 | (uint32_t)style->g0 << 8 | (uint32_t)style->b0 << 16);
                    /* Retail culls all three by the third point. R culls each
                     * against its own interpolated camera instead. */
                    ship_scene_effect_gte(g, &draw, classic ? ship_effect_scratch(ctx, 3 + k).w : NULL, "backdrop spray");
                }
            }
            if (classic) tile += 3;
        }
    }
    ship_effect_backdrop_quads(ctx, state);
    ship_effect_drawmode(ctx->renderer, ctx->dither, 1, 0);
}
