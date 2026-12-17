#ifndef SHIP_EFFECT_SCENE_SPRITE_H
#define SHIP_EFFECT_SCENE_SPRITE_H

#include "effects_internal.h"

/* Full can have a scene sprite without a GP0 packet. The same UV words and
 * additive command bits are available in the unprojected texture template. */
static inline void ship_effect_sprite_material(SceneEffect *draw, const POLY_FT4 *source, uint32_t color)
{
    POLY_FT4 material;
    ship_effect_uv(&material, source);
    setRGB0(&material, color, color >> 8, color >> 16);
    setcode(&material, 0x2e);
    ship_scene_effect_ft4(draw, &material);
}

/* Submission never waits for a witness. Check any packet retail did emit
 * against the anchor, not against the deferred size payload. */
static inline void ship_effect_sprite_check(const ShipEffects *ctx, const int32_t anchor[3], const char *site)
{
    const SceneEffectCamera camera = ship_scene_effect_camera(ctx->renderer->gte);
    const SceneEffect witness = {.kind = SCENE_EFFECT_PIXELS,
        .sprite.anchor = {anchor[0], anchor[1], anchor[2]}};
    ship_scene_effect_verify(&camera, &witness, ship_effect_scratch(ctx, 3).w, site);
}

#endif
