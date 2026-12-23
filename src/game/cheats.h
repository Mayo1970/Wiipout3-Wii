/* The Cheats page of the Wii host: race cheats as retail's flags, unlocks as an overlay
 * on the profile, so that progress and saves keep only what the player earned. */
#ifndef SHIP_GAME_CHEATS_H
#define SHIP_GAME_CHEATS_H
#include <stdbool.h>
#include <stdint.h>
#include "game_main.h"

/* Gives G the race cheats in the page's options. */
void ship_cheats_apply(const ShipGame *);
void ship_cheats_toggle(ShipGame *, unsigned cheat);
/* A typed name: the same result as the page's rows. Returns ship_cheat_codes' bits. */
uint32_t ship_cheats_code(ShipGame *, const uint8_t code[9], const uint8_t *const codes[15]);
/* What the menus offer. Valid until the next call; without unlock cheats it is player_profile. */
const PlayerProfile *ship_cheats_profile(const ShipGame *);
bool ship_cheats_mirror(const ShipGame *);
#endif
