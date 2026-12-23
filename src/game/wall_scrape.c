/* Derived from ag3-decomp; game-code notice: src/game/UPSTREAM_NOTICE. */
#include "ship_abort.h"
#include "racer_feedback.h"
#include "sound_geometry.h"
#include "wall_response.h"
#include "effect_simulation.h"
#include "effects.h"

/* 80178368: the imported weapon damage table; entry 11 is weapon 0x81's. */
extern s32 weapon_damage_table[13];

void ship_wall_scrape(Ship *ship, const TrackFace *face, const TrackPoint *corner,
                      int32_t spin, int32_t distance, const ShipWallResponse *in)
{
    if (ship->ship_index > 14)
        abort();
    int32_t strength = (int32_t)(0u - (uint32_t)distance);
    VECTOR *vel = &ship->vel;
    if (in->mode == 2) {
        if (strength < 50)
            strength = 50;
        if (strength > SHIP_WALL_SCRAPE_LIMIT)
            strength = SHIP_WALL_SCRAPE_LIMIT;
        vel->vx = (int32_t)((uint32_t)vel->vx + (uint32_t)(face->normal.vx * 2 * strength / 80));
        vel->vy = (int32_t)((uint32_t)vel->vy + (uint32_t)((face->normal.vy >> 1) * strength / 320));
        const int32_t dz = face->normal.vz * 2 * strength / 80;
        if (!in->substepped) {
            ship->pos.vx = (int32_t)((uint32_t)ship->pos.vx + (uint32_t)(vel->vx >> 6));
            ship->pos.vy = (int32_t)((uint32_t)ship->pos.vy + (uint32_t)(vel->vy >> 6));
        }
        vel->vx = (int32_t)((uint32_t)vel->vx - (uint32_t)((int32_t)((uint32_t)vel->vx * 5u) >> 4));
        vel->vy = (int32_t)((uint32_t)vel->vy - (uint32_t)((int32_t)((uint32_t)vel->vy * 5u) >> 5));
        vel->vz = (int32_t)((uint32_t)vel->vz + (uint32_t)dz);
        if (!in->substepped) ship->pos.vz = (int32_t)((uint32_t)ship->pos.vz + (uint32_t)(vel->vz >> 6));
        vel->vz = (int32_t)((uint32_t)vel->vz - (uint32_t)((int32_t)((uint32_t)vel->vz * 5u) >> 4));
        int32_t turn = (ship->speed >> 3) + 200;
        if (turn > 900)
            turn = 900;
        ship->rate[0] = (int16_t)(uint16_t)((uint32_t)(uint16_t)ship->rate[0] + (uint32_t)(spin > 0 ? turn : -turn));
    } else if (in->mode == SHIP_WALL_REBOUND) {
        const int32_t turn = (ship->speed >> 3) + 200;
        ship_wall_rebound(ship, face, spin, turn > 900 ? 900 : turn, in->substepped);
    }
    VECTOR at = {(int32_t)((uint32_t)ship->pos.vx + (uint32_t)(ship->dir[0] >> 3)),
                 (int32_t)((uint32_t)ship->pos.vy + (uint32_t)(ship->dir[1] >> 3)),
                 (int32_t)((uint32_t)ship->pos.vz + (uint32_t)(ship->dir[2] >> 3)), 0};
    const ShipDamage *damage = in->damage;
    ship_sound_position_play(damage->sound, damage->spatial, 5, 1, at, in->first, 0x1180);
    if (in->second)
        ship_sound_position_play(damage->sound, damage->spatial, 5, 1, at, in->second, 0x1180);
    const VECTOR velocity = {vel->vx >> 6, vel->vy >> 6, vel->vz >> 6, 0};
    const uint32_t scale = (uint32_t)weapon_damage_table[11];
    int32_t amount = (int32_t)(scale * (uint32_t)strength) >> 5;
    if ((int32_t)(scale << 2) < amount)
        amount = (int32_t)(scale << 2);
    ship_damage(damage, 0x81, ship->ship_index, amount);
    if (!(ship->flags_ec & 1))
        ship_racer_feedback_effect(&damage->racers[ship->ship_index].feedback, 0xbe00, 1, 0xe6);
    const ShipDebrisWall wall = {corner, &face->normal};
    ship_effect_debris_spawn(in->debris, in->random, 8, &at, &velocity, &wall);
}
