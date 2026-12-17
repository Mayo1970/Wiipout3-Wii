/* Derived from ag3-decomp; game-code notice: src/game/UPSTREAM_NOTICE. */
#include "effect_scene_sprite.h"
#include "effect_simulation.h"

static void scene_event(const ShipEffects *ctx, unsigned i, const int32_t anchor[3], const POLY_FT4 *texture,
                        uint32_t color, int32_t size, const uint32_t *xy, uint32_t pool)
{
    const unsigned id = ctx->events[i].id;
    const Gte *g = ctx->renderer->gte;
    SceneEffect draw;
    if (!xy && id == 4) {
        draw = (SceneEffect){.kind = SCENE_EFFECT_SIZED, .corners = 4,
            .sprite.scale = {.mode = SCENE_SIZE_SMOKE, .size = size, .dqa = g->dqa, .dqb = g->dqb}};
        memcpy(draw.sprite.anchor, anchor, sizeof draw.sprite.anchor);
    } else {
        const int32_t offset = -(size >> 1);
        draw = ship_scene_effect_rect(anchor, offset, offset, size, size);
    }
    if (id == 3 || id == 4) draw.space |= SCENE_EFFECT_VOLUME;
    if (ctx->event_lifetimes || !xy)
        draw.motion_key = SCENE_EFFECT_KEY_EVENT | pool | (i << 16) |
                          (ctx->event_lifetimes ? ctx->event_lifetimes[i] : 0);
    if (texture) {
        ship_effect_sprite_material(&draw, texture, color);
    } else {
        draw.flags = SCENE_DRAW_SEMI;
        draw.tpage = (id == 1 ? 2u : 1u) << 5;
        if (id == 1 && ship_scene_classic && ctx->dither) draw.tpage |= 0x200;
        ship_scene_effect_flat(&draw, color);
    }
    ship_scene_effect_gte(g, &draw, xy, "event sprite");
}

static void scene_spark(const ShipEffects *ctx, unsigned i, const int32_t anchor[3], const uint32_t *xy,
                        uint32_t pool)
{
    SceneEffect draw = ship_scene_effect_rect(anchor, 0, 0, 1, 1);
    draw.flags = SCENE_DRAW_SEMI;
    draw.tpage = 1u << 5;
    if (ship_scene_classic || pool) draw.motion_key = SCENE_EFFECT_KEY_SPARK | pool | i;
    ship_scene_effect_flat(&draw, 0xffffff);
    ship_scene_effect_gte(ctx->renderer->gte, &draw, xy, "event spark");
}

static void draw_events(ShipEffects *ctx, const ShipEffectBirths *births, uint32_t pool)
{
    ShipRenderer *renderer = ctx->renderer;
    Gte *g = renderer->gte;
    POLY_FT4 templates[2] = {0};
    const bool observe = ship_scene_on;
    const bool full = observe && (ship_scene_classic_full || ship_scene_full_world());
    const bool verify = full && ship_scene_check_projection();
    /* DPCS needs only the black far colour. Never advance the game's colour
     * FIFO for a sprite that failed native projection. */
    Gte fade_gte;
    if (full) gte_reset(&fade_gte);
    if (!pool) ship_effect_camera(ctx);
    ship_effect_texture(&templates[0], ctx->event_texture, 1);
    ship_effect_texture(&templates[1], ctx->event_texture_two, 1);
    for (unsigned i = 0; i < *ctx->event_mask; ++i) {
        EventRec48 *record = &ctx->events[i];
        if (!record->active)
            continue;
        unsigned id = record->id;
        /* GP0 quantizes each puff before additive blending. At 8x the
         * divided tint is nearly black even on a white texel. Draw one
         * retail-strength sample per PAL update, keeping all samples in R.
         * A new slot not yet counted by the first substep was born at PAL. */
        const bool smoke = id == 4 && births;
        const bool extra = smoke && births->event_seen[i] == ctx->event_lifetimes[i] &&
                           (births->event[i] & SHIP_EFFECT_PHASE);
        const bool remastered = ship_scene_on && !ship_scene_classic;
        if (extra && !remastered)
            continue;
        int32_t anchor[3];
        if (observe)
            for (unsigned a = 0; a < 3; ++a) anchor[a] = record->data[a] + ctx->scratch[a];
        const uint32_t tint = smoke && !extra ? SHIP_SMOKE_RGB : record->src_word;
        if (full) {
            if (id < 6) {
                const uint32_t color = ship_effect_fade(&fade_gte, remastered ? record->src_word : tint,
                                                        record->word_24);
                scene_event(ctx, i, anchor, id < 2 ? NULL : &templates[id == 4], color, record->stack_arg2, NULL, pool);
            }
            if (record->pad_2c) scene_spark(ctx, i, anchor, NULL, pool);
        }
        if (pool) continue;
        /* Retail outcomes: 0-2 axis out of range, 3 culled, 4 drawn. */
        unsigned outcome = 0, line_outcome = 0;
        if (id < 6) {
            bool textured = id >= 2;
            void *packet = renderer->packets;
            renderer->packets += textured ? sizeof(POLY_FT4) : sizeof(POLY_F4);
            if (textured)
                ship_effect_uv(packet, &templates[id == 4]);
            outcome = ship_effect_project_axis(ctx, record->data);
            if (outcome == 3) {
                ctx->scratch[5] = id == 4 ? gte_read_data(g, 8) : gte_read_ctrl(g, 31);
                bool visible =
                    id == 4 ? (int32_t)ctx->scratch[4] > 0 : !(ctx->scratch[5] & 0x80460000u);
                outcome += visible;
                if (visible) {
                    uint32_t color = ship_effect_fade(g, tint, record->word_24);
                    int32_t sx = (uint16_t)ctx->scratch[3], sy = ctx->scratch[3] >> 16;
                    int32_t size = record->stack_arg2, half = size >> 1;
                    if (id == 4) {
                        int32_t fade = 4096 - (int32_t)ctx->scratch[5];
                        if (fade < 1024)
                            fade = 1024;
                        int32_t product = size * fade;
                        half = product >> 13;
                        size = product >> 12;
                    }
                    ShipOrderingTag *bucket = renderer->ot + (ctx->scratch[4] >> 6);
                    if (textured) {
                        POLY_FT4 *p = packet;
                        setlen(p, 9);
                        setcode(p, 0x2e);
                        setRGB0(p, color, color >> 8, color >> 16);
                        setXY4(p, sx - half, sy - half, sx - half + size, sy - half, sx - half,
                               sy - half + size, sx - half + size, sy - half + size);
                        if (!extra) ship_renderer_link(bucket, p);
                    } else {
                        POLY_F4 *p = packet;
                        setlen(p, 5);
                        setcode(p, 0x2a);
                        setRGB0(p, color, color >> 8, color >> 16);
                        setXY4(p, sx - half, sy - half, sx - half + size, sy - half, sx - half,
                               sy - half + size, sx - half + size, sy - half + size);
                        if (id == 1) {
                            DR_MODE *mode1 = (void *)renderer->packets;
                            renderer->packets += sizeof *mode1;
                            DR_MODE *mode2 = (void *)renderer->packets;
                            renderer->packets += sizeof *mode2;
                            SetDrawMode(mode1, 1, ctx->dither, GetTPage(0, 2, 0, 0), NULL);
                            SetDrawMode(mode2, 1, ctx->dither, GetTPage(0, 1, 0, 0), NULL);
                            ship_renderer_link(bucket, mode2);
                            ship_renderer_link(bucket, p);
                            ship_renderer_link(bucket, mode1);
                        } else
                            ship_renderer_link(bucket, p);
                    }
                    if (smoke && !extra && remastered)
                        color = ship_effect_fade(g, record->src_word, record->word_24);
                    if (observe && !full)
                        scene_event(ctx, i, anchor, textured ? packet : NULL, color, size, ship_effect_scratch(ctx, 3).w, 0);
                    else if (verify)
                        ship_effect_sprite_check(ctx, anchor, "event sprite");
                }
            }
        }
        if (record->pad_2c) {
            LINE_F2 *line = (void *)renderer->packets;
            renderer->packets += sizeof *line;
            line_outcome = 1 + ship_effect_project_axis(ctx, record->data);
            if (line_outcome == 4) {
                ctx->scratch[5] = gte_read_ctrl(g, 31);
                line_outcome += !(ctx->scratch[5] & 0x80460000u);
                if (!(ctx->scratch[5] & 0x80460000u)) {
                    setLineF2(line);
                    setcode(line, 0x42);
                    setRGB0(line, 255, 255, 255);
                    line->x0 = line->x1 = ctx->scratch[3];
                    line->y0 = line->y1 = ctx->scratch[3] >> 16;
                    ship_renderer_link(renderer->ot + (ctx->scratch[4] >> 6), line);
                    if (observe && !full) scene_spark(ctx, i, anchor, ship_effect_scratch(ctx, 3).w, 0);
                    else if (verify) ship_effect_sprite_check(ctx, anchor, "event spark");
                    record->pad_2c = 0;
                }
            }
        }
    }
}

void ship_effect_events(ShipEffects *ctx, const ShipEffectBirths *births)
{
    draw_events(ctx, births, 0);
}

void ship_full_sprites(ShipEffects *ctx)
{
    if (!ship_scene_on || !(ship_scene_classic_full || ship_scene_full_world())) return;
    ship_effect_translation(ctx);
    draw_events(ctx, NULL, SCENE_EFFECT_PRIVATE);
    ship_full_particles(ctx);
}
