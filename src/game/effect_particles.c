/* Derived from ag3-decomp; game-code notice: src/game/UPSTREAM_NOTICE. */
#include "effect_scene_sprite.h"

static void scene_particle(const ShipEffects *ctx, const ParticleRecord *record, unsigned i,
                           SceneEffect *draw, const uint32_t *xy, uint32_t pool)
{
    draw->sprite.anchor[0] = record->data0 + ctx->scratch[0];
    draw->sprite.anchor[1] = record->data1 + ctx->scratch[1];
    draw->sprite.anchor[2] = record->data2 + ctx->scratch[2];
    if (ctx->particle_lifetimes || !xy)
        draw->motion_key = SCENE_EFFECT_KEY_PARTICLE | pool | i << 16 |
                           (ctx->particle_lifetimes ? ctx->particle_lifetimes[i] : 0);
    const SceneWallPlane *wall = ctx->particle_walls ? &ctx->particle_walls[i] : NULL;
    if (wall && (wall->normal[0] || wall->normal[1] || wall->normal[2])) {
        draw->space |= SCENE_EFFECT_WALL;
        draw->wall = *wall;
    }
    if (record->id != 2) {
        /* A type 4 particle stops shrinking at 8 pixels, from depth
         * ceil((size - 8) * 16384 / size). */
        draw->space |= SCENE_EFFECT_VOLUME | SCENE_EFFECT_PARTICLE;
        const uint64_t a = record->stack_arg0;
        draw->shrink_depth = record->id == 4 && a > 8 ? (int32_t)((((a - 8) << 14) + a - 1) / a) : 0;
        if (draw->motion_key) ship_scene_floor_contacts(draw->motion_key, record->section, ctx->circuit);
    }
    ship_scene_effect_gte(ctx->renderer->gte, draw, xy, "particle");
}

static void particle_axes(int16_t axis[2][2], uint32_t rotation)
{
    for (unsigned k = 0; k < 2; ++k) {
        axis[k][0] = rcos(rotation + k * 1024);
        axis[k][1] = rsin(rotation + k * 1024);
    }
}

static void draw_particles(ShipEffects *ctx, uint32_t pool)
{
    ShipRenderer *renderer = ctx->renderer;
    Gte *g = renderer->gte;
    POLY_FT4 templates[2] = {0};
    const bool full = ship_scene_on && (ship_scene_classic_full || ship_scene_full_world());
    const bool observe = ship_scene_on && !full;
    const bool verify = full && ship_scene_check_projection();
    Gte fade_gte;
    if (full) gte_reset(&fade_gte);
    if (!pool) ship_effect_camera(ctx);
    ship_effect_texture(&templates[0], ctx->particle_texture, 1);
    ship_effect_texture(&templates[1], ctx->particle_texture, 2);
    for (unsigned i = 0; i < SCENE_PARTICLE_COUNT; ++i) {
        const ParticleRecord *record = &ctx->particles[i].body;
        if (!record->active || record->id > 4)
            continue;
        const POLY_FT4 *source = record->id < 3
                                     ? &templates[record->id == 1]
                                     : &ctx->particle_templates[record->id - 3][record->kind];
        SceneEffect draw;
        if (full) {
            static const uint8_t mode[] = {SCENE_SIZE_ROTATED, SCENE_SIZE_ROTATED, SCENE_SIZE_PERSPECTIVE,
                                           SCENE_SIZE_GROW, SCENE_SIZE_SHRINK};
            draw = (SceneEffect){.kind = SCENE_EFFECT_SIZED, .corners = 4,
                .sprite.scale = {.size = record->stack_arg0, .mode = mode[record->id]}};
            if (record->id < 3) particle_axes(draw.sprite.scale.axis, record->rotation);
            ship_effect_sprite_material(&draw, source, ship_effect_fade(&fade_gte, record->src_word, record->progress));
            scene_particle(ctx, record, i, &draw, NULL, pool);
        }
        if (pool) continue;
        ship_gte_vector(g, 0, record->data0 + (uint16_t)ctx->scratch[0],
                           record->data1 + (uint16_t)ctx->scratch[1],
                           record->data2 + (uint16_t)ctx->scratch[2]);
        gte_execute(g, 0x4a180001);
        ship_effect_screen(ctx);
        int32_t depth = ctx->scratch[4];
        if (record->id == 4 ? (uint32_t)(depth - 1) >= 32767 : depth <= 0)
            continue;
        POLY_FT4 *poly = (void *)renderer->packets;
        renderer->packets += sizeof *poly;
        ship_effect_uv(poly, source);
        uint32_t color = ship_effect_fade(g, record->src_word, record->progress);
        setRGB0(poly, color, color >> 8, color >> 16);
        int32_t size;
        if (record->id == 2) {
            size = (int32_t)(record->stack_arg0 << 10) / depth;
        } else if (record->id == 3) {
            int32_t scale = ctx->scratch[3 + i];
            size = record->stack_arg0;
            if (scale < 2048) {
                size = (int32_t)((uint32_t)size * (uint32_t)scale) >> 11;
                if (size < 12)
                    size = 12;
            }
        } else {
            size = record->stack_arg0 - ((int32_t)(record->stack_arg0 * (uint32_t)depth) >> 14);
            if (size < 8)
                size = 8;
        }
        int32_t sx = (uint16_t)ctx->scratch[3], sy = ctx->scratch[3] >> 16;
        if (record->id < 3) {
            int16_t axes[2][2];
            if (!full) particle_axes(axes, record->rotation);
            const int16_t (*axis)[2] = full ? draw.sprite.scale.axis : axes;
            int32_t x = (int32_t)((uint32_t)axis[0][0] * (uint32_t)size) >> 12;
            int32_t y = (int32_t)((uint32_t)axis[0][1] * (uint32_t)size) >> 12;
            int32_t x2 = (int32_t)((uint32_t)axis[1][0] * (uint32_t)size) >> 12;
            int32_t y2 = (int32_t)((uint32_t)axis[1][1] * (uint32_t)size) >> 12;
            setXY4(poly, sx - x2, sy - y2, sx + x, sy + y, sx - x, sy - y, sx + x2, sy + y2);
            if (observe) {
                draw = (SceneEffect){ .kind = SCENE_EFFECT_PIXELS, .corners = 4,
                    .sprite.offset = {{-x2, -y2}, {x, y}, {-x, -y}, {x2, y2}} };
            }
        } else {
            int32_t half = size >> 1;
            setXY4(poly, sx - half, sy - half, sx - half + size, sy - half, sx - half,
                   sy - half + size, sx - half + size, sy - half + size);
            if (observe) {
                int32_t scene_size = size;
                if (record->id == 3) {
                    /* Retail indexes shared scratch by particle slot instead
                     * of using this particle's SZ. Keep that for the classic
                     * packet, but don't project stale renderer work as size in R. */
                    scene_size = record->stack_arg0;
                    if (depth < 2048) {
                        scene_size = (int32_t)((int64_t)scene_size * depth >> 11);
                        if (scene_size < 12)
                            scene_size = 12;
                    }
                }
                const int32_t offset = -(scene_size >> 1);
                draw = ship_scene_effect_rect((const int32_t[3]){0}, offset, offset, scene_size, scene_size);
            }
        }
        setlen(poly, 9);
        setcode(poly, 0x2e);
        ship_renderer_link(renderer->ot + (depth >> 7), poly);
        if (observe) {
            ship_scene_effect_ft4(&draw, poly);
            scene_particle(ctx, record, i, &draw, ship_effect_scratch(ctx, 3).w, 0);
        } else if (verify) {
            ship_effect_sprite_check(ctx, draw.sprite.anchor, "particle");
        }
    }
}

void ship_effect_particles(ShipEffects *ctx)
{
    draw_particles(ctx, 0);
}

void ship_full_particles(ShipEffects *ctx)
{
    draw_particles(ctx, SCENE_EFFECT_PRIVATE);
}
