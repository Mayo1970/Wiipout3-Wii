/* Derived from ag3-decomp; game-code notice: src/game/UPSTREAM_NOTICE. */
#include "effects.h"
#include "ship_geometry.h"
#include "gte_native.h"
#include "scene_effect.h"
#include <libgte.h>
#include "ship_abort.h"

static int32_t add(int32_t a, int32_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }
static int32_t mul(int32_t a, int32_t b) { return (int32_t)((uint32_t)a * (uint32_t)b); }

static POLY_FT4 *packet(ShipSpawnEffects *state, unsigned bank, unsigned slot, unsigned buffer)
{
    if (buffer > 2)
        abort(); /* retail indexes past the three retained packet copies */
    return &state->packets[bank][slot][buffer];
}

static void texture(POLY_FT4 *out, const QuadTextureResource *tex, int16_t count)
{
    out->u0 = tex->u_top_left[0];
    out->v0 = tex->v_top_left[0];
    out->u1 = tex->u_top_right[0];
    out->v1 = tex->v_top_right[0];
    out->u2 = tex->u_bottom_left[0];
    out->v2 = tex->v_bottom_left[0];
    out->u3 = tex->u_bottom_right[0];
    out->v3 = tex->v_bottom_right[0];
    out->tpage = getTPage(0, count, tex->pixel_x, tex->pixel_y);
    out->clut = tex->header.component_2_or_clut;
}

/* Upright quad: top edge at y, w wide and h tall from x. */
static void upright(POLY_FT4 *out, int32_t x, int32_t y, int32_t w, int32_t h)
{
    out->y0 = out->y1 = (int16_t)y;
    out->y2 = out->y3 = (int16_t)(y + h);
    out->x0 = out->x2 = (int16_t)x;
    out->x1 = out->x3 = (int16_t)(x + w);
}

/* Size adjustment: grows below depth 1024, shrinks by up to 48 beyond 4096. */
static int32_t distance_adjust(int32_t z)
{
    int32_t adjust = z < 1024 ? ((1024 - z) << 6) >> 10 : 0;
    if (z > 4096) {
        adjust = (z - 4096) >> 3;
        if (adjust > 48)
            adjust = 48;
        adjust = -adjust;
    }
    return adjust;
}

static void advance(SpawnRecord *record)
{
    record->x = add(record->x, record->a.vx);
    record->y = add(record->y, record->a.vy);
    record->z = add(record->z, record->a.vz);
}

void ship_effect_spawns(ShipEffects *ctx, ShipSpawnEffects *state, const ShipSpawnFrame *frame)
{
    static const int32_t fade_scales[8] = {1966, 2826, 3358, 3686, 3891, 4014, 4014, 4096};
    Gte *g = ctx->renderer->gte;
    const ViewObject *eye = ctx->camera->object;
    const int32_t eye_x = eye->x, eye_y = eye->y, eye_z = eye->z;
    for (unsigned slot = 0; slot < 4; ++slot) {
        SpawnRecord *record = &state->records[slot];
        if (record->life <= 0)
            continue;
        /* PAL 2X-8X: the effect update stepped the record already. */
        if (!frame->stepped) {
            ship_effect_spawn_step(record, frame->random_state);
            if (record->kind > 0)
                --record->kind;
        }
        if (record->kind != 0)
            continue;
        if (!frame->stepped && --record->state <= 0) {
            --record->initial_duration;
            if (record->initial_duration == 0) {
                record->initial_duration = record->duration;
                --record->life;
            }
        }
        int32_t image = record->life;
        int32_t x = add(record->x, eye_x), y = add(record->y, eye_y), z = add(record->z, eye_z);
        if (record->owner >= 0) {
            if (record->owner > 14)
                abort(); /* retail reads past the fifteen ships */
            const VECTOR *pos = &frame->ships[record->owner].pos;
            x = add(x, pos->vx);
            y = add(y, pos->vy);
            z = add(z, pos->vz);
        }
        if (ship_abs(x) > 32767) continue;
        if (ship_abs(z) > 32767) continue;
        ship_gte_vector(g, 0, x, y, z);
        gte_execute(g, 0x4a180001);
        const uint32_t sxy = gte_read_data(g, 14);
        const int32_t depth = (int32_t)gte_read_data(g, 19);
        if (gte_read_ctrl(g, 31) & 0x80460000)
            continue;
        const bool observe = ship_scene_on && !ship_scene_classic;
        SceneEffect draw;
        const POLY_FT4 *material = NULL;
        const int32_t anchor[3] = {x, y, z};
        int32_t sx = (int16_t)sxy, sy = (int16_t)(sxy >> 16);
        if (record->enabled == 0) {
            if (image > 15)
                abort(); /* retail reads past the sixteen frame textures */
            const int32_t adjust = depth < 1024 ? ((1024 - depth) << 7) >> 10 : 0;
            const int32_t scale = mul(adjust + 64, record->size), h = scale >> 12;
            const int32_t w = mul(h, frame->aspect) / 160;
            POLY_FT4 *out = packet(state, 0, slot, frame->buffer);
            out->r0 = record->tint_rgb[0];
            out->g0 = record->tint_rgb[1];
            out->b0 = record->tint_rgb[2];
            upright(out, sx - (w >> 1), sy - (scale >> 13), w, h);
            texture(out, frame->frames[image], record->count);
            ship_renderer_link(&ctx->renderer->ot[depth >> 6], out);
            if (observe) {
                draw = ship_scene_effect_rect(anchor, -(w >> 1), -(scale >> 13), w, h);
                material = out;
            }
            if (!frame->stepped) advance(record);
        }
        if (record->enabled == 2) {
            if (image >= 8)
                image = 7;
            const int32_t factor = mul(distance_adjust(depth) + 64, fade_scales[7 - image]) >> 12;
            const int32_t scale = mul(factor, record->size), h = scale >> 12;
            const int32_t w = mul(h, frame->aspect) / 160;
            POLY_FT4 *out = packet(state, 2, slot, frame->buffer);
            out->r0 = out->g0 = out->b0 = (uint8_t)(record->scale >> 12);
            upright(out, sx - (w >> 1), sy - (scale >> 13), w, h);
            texture(out, frame->fades[image], record->count);
            ship_renderer_link(&ctx->renderer->ot[depth >> 6], out);
            if (observe) {
                draw = ship_scene_effect_rect(anchor, -(w >> 1), -(scale >> 13), w, h);
                material = out;
            }
            if (!frame->stepped) advance(record);
        }
        if (record->enabled == 1) {
            const int32_t scale = mul(distance_adjust(depth) + 128, record->size), h = scale >> 12;
            const int32_t w = mul(h, frame->aspect) / 160;
            sy -= scale >> 13;
            sx -= w >> 1;
            POLY_FT4 *out = packet(state, 1, slot, frame->buffer);
            static const int32_t turns[4] = {0, 0x400, 0xc00, 0x800};
            u_char *corners[4][2] = {{PSYZ_PRIM_AT(out, x0), PSYZ_PRIM_AT(out, y0)},
                                     {PSYZ_PRIM_AT(out, x1), PSYZ_PRIM_AT(out, y1)},
                                     {PSYZ_PRIM_AT(out, x2), PSYZ_PRIM_AT(out, y2)},
                                     {PSYZ_PRIM_AT(out, x3), PSYZ_PRIM_AT(out, y3)}};
            if (observe) {
                draw = (SceneEffect){ .kind = SCENE_EFFECT_PIXELS, .corners = 4,
                    .sprite.anchor = {x, y, z} };
                material = out;
            }
            for (unsigned corner = 0; corner < 4; ++corner) {
                const int32_t angle = add(record->angle, turns[corner]);
                const int32_t c = rcos(angle);
                const int32_t s = rsin(angle);
                const int32_t dx = (mul(w, c) >> 12) - (mul(h, s) >> 12);
                const int32_t dy = (mul(w, s) >> 12) + (mul(h, c) >> 12);
                psyz_prim_put16(corners[corner][0], (uint16_t)(sx + dx));
                psyz_prim_put16(corners[corner][1], (uint16_t)(sy + dy));
                if (observe) {
                    draw.sprite.offset[corner][0] = dx - (w >> 1);
                    draw.sprite.offset[corner][1] = dy - (scale >> 13);
                }
            }
            out->r0 = out->g0 = out->b0 = (uint8_t)(record->scale >> 12);
            texture(out, frame->spark, record->count);
            ship_renderer_link(&ctx->renderer->ot[depth >> 6], out);
            if (!frame->stepped) advance(record);
        }
        if (material) {
            ship_scene_effect_ft4(&draw, material);
            ship_scene_effect_gte(g, &draw, &sxy, "spawn sprite");
        }
    }
}
