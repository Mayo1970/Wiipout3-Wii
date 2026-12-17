/* Derived from ag3-decomp; game-code notice: src/game/UPSTREAM_NOTICE. */
#include "effects_internal.h"
#include "racer_effects.h"

/* Both rasterizers consume the previous read, before requesting the next
 * one. Only complete pixel pairs participate, even for an odd-sized box. */
int32_t ship_effect_glow_volume(int32_t *brightness, const uint32_t *pixels, int32_t total, uint32_t mask)
{
    int32_t lit = 0;
    for (int32_t i = 0; i < (total >> 1); ++i) {
        /* StoreImage fills PS1 (little-endian) memory, also on big-endian hosts. */
        const uint32_t pair = ship_asset_u32(&pixels[i]);
        lit += (pair & mask) == mask;
        lit += (pair >> 16 & mask) == mask;
    }
    const int32_t count = lit * 0xff / total;
    int32_t value = (int32_t)((uint32_t)count +
        (uint32_t)((int32_t)((uint32_t)*brightness - (uint32_t)count) >> 1));
    *brightness = value < 0 ? 0 : value;
    value = (int32_t)((uint32_t)*brightness << 3);
    return value < 0 ? 0 : value > 255 ? 255 : value;
}

int32_t ship_effect_glow_sample(RacerTrailState *state, const Racer *racers, int32_t index,
                                const Racer *player, int32_t clock, uint32_t pixels[0x1000])
{
    if (state->glow_box_clock != (int32_t)((uint32_t)clock - 1u) && state->glow_box_clock != clock)
        return 0;
    const uint32_t mask = player->destroyed ? 0x4210 : 0x7fff;
    const int32_t total = state->glow_box_width * state->glow_box_height;
    if (total > 0x1000 || total == 0)
        return 0;
    int32_t value = 0;
    if (ship_racer_type_zero(racers, index)) {
        value = ship_effect_glow_volume(&state->glow_brightness, pixels, total, mask);
        /* Retail passes the state box itself as the RECT. An idle GPU runs
         * the read at once and clamps the caller's width and height in
         * place; a queued read clamps its own copy and leaves rect as is. */
        RECT rect = {state->glow_box_x, state->glow_box_y, state->glow_box_width, state->glow_box_height};
        StoreImage(&rect, pixels);
        state->glow_box_width = rect.w;
        state->glow_box_height = rect.h;
    }
    return value;
}
