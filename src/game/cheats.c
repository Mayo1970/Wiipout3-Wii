#include "cheats.h"
#include "game_state.h"
#include "record_name.h"

/* Each cheat's index in retail's code table (80173a3c). */
static const uint8_t code_of[LINK_CHEATS] = {
    [LINK_CHEAT_NOFEAR] = 5, [LINK_CHEAT_NOPAIN] = 6, [LINK_CHEAT_UNLIMIT] = 7, [LINK_CHEAT_AXCEL] = 11,
    [LINK_CHEAT_DROIDS] = 12, [LINK_CHEAT_COLLIDE] = 8, [LINK_CHEAT_ALLTRACK] = 0, [LINK_CHEAT_PROTO] = 1,
    [LINK_CHEAT_PHANTOM] = 2, [LINK_CHEAT_ALLTNT] = 3, [LINK_CHEAT_ALLCNG] = 4, [LINK_CHEAT_CRAFTS] = 10,
    [LINK_CHEAT_MIRROR] = 9,
};
enum { CODE_NOWALLS = 14 };

static bool on(const ShipGame *game, unsigned cheat)
{
    const LinkWiiOptions *wii = &game->port_settings.wii;
    return wii->present && (wii->cheats & (1u << cheat));
}

void ship_cheats_apply(const ShipGame *game)
{
    if (!game->port_settings.wii.present) return;
    race_cheat_flags.shield_gate = on(game, LINK_CHEAT_NOFEAR);
    race_cheat_flags.zero_gate = on(game, LINK_CHEAT_NOPAIN);
    race_cheat_flags.unlimited_pickups = on(game, LINK_CHEAT_UNLIMIT);
    race_cheat_flags.mirror_and_craft_cheats[1] = on(game, LINK_CHEAT_AXCEL);
    race_cheat_flags.boosted_handling = on(game, LINK_CHEAT_DROIDS);
    race_cheat_flags.collision_cheat = on(game, LINK_CHEAT_COLLIDE);
}

void ship_cheats_toggle(ShipGame *game, unsigned cheat)
{
    ShipPortSettings *page = &game->port_settings;
    page->wii.cheats ^= (uint16_t)(1u << cheat);
    page->wii_changed = true;
    ship_cheats_apply(game);
    if (cheat < LINK_CHEAT_UNLOCKS) return;
    if (cheat == LINK_CHEAT_MIRROR) event_script_flags = on(game, cheat);
    if (on(game, cheat) || !game->frontend.pages) return;
    /* A menu can still point at a choice that is locked again; the first ones never are. */
    static const uint8_t pages[] = {4, 5, 6, 7, 8, 9, 32};
    for (unsigned i = 0; i < sizeof pages; ++i) game->frontend.pages[pages[i]].selected = 0;
}

uint32_t ship_cheats_code(ShipGame *game, const uint8_t code[9], const uint8_t *const codes[15])
{
    if (!game->port_settings.wii.present) return ship_cheat_codes(code, codes, &race_cheat_flags, &player_profile);
    static PlayerProfile unused;
    RaceFlags typed = {0};
    const uint32_t matched = ship_cheat_codes(code, codes, &typed, &unused);
    /* Retail's unlock codes only switch on; its race codes toggle. */
    for (unsigned cheat = 0; cheat < LINK_CHEATS; ++cheat)
        if ((matched & (1u << code_of[cheat])) && !(cheat >= LINK_CHEAT_UNLOCKS && on(game, cheat)))
            ship_cheats_toggle(game, cheat);
    if (matched & (1u << CODE_NOWALLS)) race_cheat_flags.height_gate ^= 1;
    return matched;
}

const PlayerProfile *ship_cheats_profile(const ShipGame *game)
{
    static PlayerProfile view;
    const LinkWiiOptions *wii = &game->port_settings.wii;
    if (!wii->present || !(wii->cheats >> LINK_CHEAT_UNLOCKS)) return &player_profile;
    view = player_profile;
    const RaceFlags flags = {
        .unlock_cheats = {0, on(game, LINK_CHEAT_ALLTRACK), on(game, LINK_CHEAT_PROTO), on(game, LINK_CHEAT_PHANTOM),
                          on(game, LINK_CHEAT_ALLTNT), on(game, LINK_CHEAT_ALLCNG)},
        .mirror_and_craft_cheats = {on(game, LINK_CHEAT_CRAFTS)},
    };
    ship_cheat_unlocks(&flags, &view);
    return &view;
}

bool ship_cheats_mirror(const ShipGame *game)
{
    return race_cheat_flags.unlock_cheats[0] || on(game, LINK_CHEAT_MIRROR);
}
