/* Derived from ag3-decomp; game-code notice: src/game/UPSTREAM_NOTICE. */
#include "effects_internal.h"

static void weather_sprite(ShipEffects *ctx, const LaneSlot *slot, unsigned column, unsigned i,
                           int32_t w, int32_t h, uint32_t rgb, bool dot)
{
    const uint8_t *point = slot->particles + (column + i) * 24 + 4;
    const int32_t anchor[3] = { ship_asset_u32(point) + ctx->scratch[0],
        ship_asset_u32(point + 4) + ctx->scratch[1], ship_asset_u32(point + 8) + ctx->scratch[2] };
    SceneEffect draw = ship_scene_effect_rect(anchor, dot ? 0 : -(w >> 1), dot ? 0 : -(h >> 1), w, h);
    draw.flags = SCENE_DRAW_SEMI;
    ship_scene_effect_flat(&draw, rgb);
    ship_scene_effect_gte(ctx->renderer->gte, &draw, ship_effect_scratch(ctx, 3 + i).w, "weather");
}
void ship_effect_weather(ShipEffects *ctx, const ShipWeatherEffects *weather)
{
    Gte *g = ctx->renderer->gte;
    ship_effect_camera(ctx);
    gte_write_ctrl(g, 27, (uint32_t)-16384);
    gte_write_ctrl(g, 28, 0x1400000);
    const LaneTable *table = weather->lanes;
    TILE_1 *dot = weather->dots + weather->buffer * table->params[2];
    TILE *tile = weather->tiles + weather->buffer * table->params[1] +
                 (ship_effect_random(weather->random_state) & 3);
    int32_t dots = 0, tiles = 0;
    for (int32_t lane = 0; lane < table->lane_count; ++lane)
        for (unsigned row = 0; row < 30; ++row) {
            const LaneSlot *slot = &table->slots[lane][row];
            if (!slot->in_view_range)
                continue;
            for (unsigned column = 0; column < 12; column += 3) {
                for (unsigned vertex = 0; vertex < 3; ++vertex) {
                    const uint8_t *point = slot->particles + (column + vertex) * 24 + 4;
                    ship_gte_vector(g, vertex, ship_asset_u32(point) + ctx->scratch[0],
                                       ship_asset_u32(point + 4) + ctx->scratch[1],
                                       ship_asset_u32(point + 8) + ctx->scratch[2]);
                }
                gte_execute(g, 0x4a280030);
                for (unsigned i = 0; i < 3; ++i)
                    ctx->scratch[3 + i] = gte_read_data(g, 12 + i);
                ctx->scratch[6] = gte_read_data(g, 19);
                ctx->scratch[7] = gte_read_data(g, 8);
                int32_t depth = ctx->scratch[6];
                if (depth > 10000) {
                    if (dots < table->params[2]) {
                        uint32_t rgb = ship_effect_fade(g, 0x78507f, ctx->scratch[7]);
                        for (unsigned i = 0; i < 3; ++i) {
                            dot[i].r0 = rgb;
                            dot[i].g0 = rgb >> 8;
                            dot[i].b0 = rgb >> 16;
                            setlen(&dot[i], 2);
                            setcode(&dot[i], 0x6a);
                            dot[i].x0 = ctx->scratch[3 + i];
                            dot[i].y0 = ctx->scratch[3 + i] >> 16;
                            addPrim(&ctx->renderer->ot[depth >> 6], &dot[i]);
                            if (ship_scene_on && !ship_scene_classic) weather_sprite(ctx, slot, column, i, 1, 1, rgb, true);
                        }
                        dots += 3;
                        dot += 3;
                    }
                } else if (depth > 64 && tiles < table->params[1]) {
                    uint32_t rgb = ship_effect_fade(g, 0x78507f, ctx->scratch[7]);
                    for (unsigned i = 0; i < 3; ++i) {
                        tile[i].r0 = rgb;
                        tile[i].g0 = rgb >> 8;
                        tile[i].b0 = rgb >> 16;
                        setlen(&tile[i], 3);
                        setcode(&tile[i], 0x62);
                        tile[i].x0 = (int16_t)ctx->scratch[3 + i] - (tile[i].w >> 1);
                        tile[i].y0 = (int16_t)(ctx->scratch[3 + i] >> 16) - (tile[i].h >> 1);
                        addPrim(&ctx->renderer->ot[depth >> 6], &tile[i]);
                        if (ship_scene_on && !ship_scene_classic) weather_sprite(ctx, slot, column, i, tile[i].w, tile[i].h, rgb, false);
                    }
                    tiles += 3;
                    tile += 3;
                }
            }
        }
}
