/* Retail GAME and digital button setup (800caaa0, 800cce40, 800cade0).
 * Game-code notice: src/game/UPSTREAM_NOTICE. */
#include "settings_game.h"
#include "cheats.h"
#include "game_state.h"
#include "progression.h"
#include "wipe/pad.h"
#include <string.h>

static const uint8_t grids[] = {1, 4, 8, 12};

const char *ship_settings_game_label(ShipGameOption option)
{
    static const char *const labels[] = {
        [SHIP_GAME_OPTION_VIEW] = "GAME VIEW",
        [SHIP_GAME_OPTION_OPPONENTS] = "OPPONENTS",
        [SHIP_GAME_OPTION_WEAPONS] = "WEAPONS",
        [SHIP_GAME_OPTION_CHECKPOINTS] = "CHECKPOINTS",
        [SHIP_GAME_OPTION_FLIP_TRACKS] = "FLIP TRACKS",
    };
    return labels[option];
}

const char *ship_settings_game_value(const ShipGame *game, ShipGameOption option)
{
    const RosterEntry *entry = &game->entry;
    unsigned id;
    switch (option) {
    case SHIP_GAME_OPTION_VIEW:
        id = 43 + (entry->camera_preset < 3 ? entry->camera_preset : 1);
        break;
    case SHIP_GAME_OPTION_OPPONENTS:
        switch (entry->configured_grid_size) {
        case 4: return "4";
        case 8: return "8";
        case 12: return "12";
        default: id = 46; break;
        }
        break;
    case SHIP_GAME_OPTION_WEAPONS: id = entry->weapons_enabled ? 47 : 48; break;
    case SHIP_GAME_OPTION_CHECKPOINTS: id = entry->checkpoints_enabled ? 49 : 50; break;
    case SHIP_GAME_OPTION_FLIP_TRACKS: id = event_script_flags ? 49 : 50; break;
    default: return NULL;
    }
    return (const char *)game->language.strings[id];
}

bool ship_settings_game_available(const ShipGame *game, ShipGameOption option, bool paused)
{
    if (paused) return false;
    switch (option) {
    case SHIP_GAME_OPTION_VIEW: return true;
    case SHIP_GAME_OPTION_OPPONENTS:
    case SHIP_GAME_OPTION_WEAPONS:
    case SHIP_GAME_OPTION_CHECKPOINTS: return race_link_mode != 1;
    case SHIP_GAME_OPTION_FLIP_TRACKS: return race_link_mode != 1 && ship_cheats_mirror(game);
    default: return false;
    }
}

bool ship_settings_game_step(ShipGame *game, ShipGameOption option, int direction)
{
    if (!direction || !ship_settings_game_available(game, option, false)) return false;
    RosterEntry *entry = &game->entry;
    switch (option) {
    case SHIP_GAME_OPTION_VIEW:
        entry->camera_preset = (uint8_t)((entry->camera_preset + (direction < 0 ? 2 : 1)) % 3);
        break;
    case SHIP_GAME_OPTION_OPPONENTS:
        for (unsigned i = 0; i < sizeof grids; ++i)
            if (entry->configured_grid_size == grids[i]) {
                entry->configured_grid_size = grids[(i + (direction < 0 ? 3 : 1)) % sizeof grids];
                return true;
            }
        return false;
    case SHIP_GAME_OPTION_WEAPONS: entry->weapons_enabled ^= 1; break;
    case SHIP_GAME_OPTION_CHECKPOINTS: entry->checkpoints_enabled ^= 1; break;
    case SHIP_GAME_OPTION_FLIP_TRACKS: event_script_flags ^= 1; break;
    default: return false;
    }
    return true;
}

/* Page 14's action order, also the order stored in the card's binding banks. */
static const struct {
    const char *label;
    uint8_t action;
} controls[] = {
    [SHIP_CONTROL_OPTION_ACCELERATE] = {"ACCELERATE", 5},
    [SHIP_CONTROL_OPTION_FIRE] = {"FIRE WEAPON", 1},
    [SHIP_CONTROL_OPTION_VIEW] = {"CHANGE VIEW", 0},
    [SHIP_CONTROL_OPTION_DROP] = {"DROP WEAPON", 2},
    [SHIP_CONTROL_OPTION_BRAKE_LEFT] = {"LEFT AIRBRAKE", 4},
    [SHIP_CONTROL_OPTION_BRAKE_RIGHT] = {"RIGHT AIRBRAKE", 3},
    [SHIP_CONTROL_OPTION_HYPERTHRUST] = {"HYPERTHRUST", 6},
    [SHIP_CONTROL_OPTION_REAR_VIEW] = {"REAR VIEW", 7},
};

static const struct {
    uint16_t mask;
    const char *label;
} buttons[] = {
    {PAD_TRIANGLE, "TRIANGLE"}, {PAD_CROSS, "CROSS"},
    {PAD_SQUARE, "SQUARE"}, {PAD_CIRCLE, "CIRCLE"},
    {PAD_L1, "L1"}, {PAD_L2, "L2"}, {PAD_R1, "R1"}, {PAD_R2, "R2"},
};

enum { BUTTON_COUNT = sizeof buttons / sizeof *buttons };

const char *ship_settings_control_label(ShipControlOption option)
{
    return controls[option].label;
}

const char *ship_settings_control_value(const ShipGame *game, unsigned player, ShipControlOption option)
{
    const uint16_t mask = game->controls.action[controls[option].action][player][0];
    for (unsigned i = 0; i < BUTTON_COUNT; ++i)
        if (buttons[i].mask == mask) return buttons[i].label;
    return "UNBOUND";
}

bool ship_settings_control_step(ShipGame *game, unsigned player, ShipControlOption option, int direction)
{
    if (!direction) return false;
    ShipControlMap *map = &game->controls;
    const unsigned action = controls[option].action;
    const uint16_t old = map->action[action][player][0];
    unsigned i = 0;
    while (i < BUTTON_COUNT && buttons[i].mask != old) ++i;
    const unsigned next = i == BUTTON_COUNT ? (direction < 0 ? BUTTON_COUNT - 1 : 0)
        : (i + (direction < 0 ? BUTTON_COUNT - 1 : 1)) % BUTTON_COUNT;
    const uint16_t mask = buttons[next].mask;
    /* The retail editor swaps, keeping every physical button mapped once.
     * Digital and DualShock button banks are the same, while NeGcon is not. */
    for (unsigned row = 0; row < SHIP_CONTROL_OPTION_COUNT; ++row) {
        if (map->action[row][player][0] != mask) continue;
        map->action[row][player][0] = map->action[row][player][2] = old;
        break;
    }
    map->action[action][player][0] = map->action[action][player][2] = mask;
    return true;
}

void ship_settings_control_reset(ShipGame *game, unsigned player)
{
    ShipControlMap defaults;
    ship_control_map_defaults(&defaults);
    for (unsigned row = 0; row < SHIP_CONTROL_OPTION_COUNT; ++row)
        game->controls.action[row][player][0] = game->controls.action[row][player][2] = defaults.action[row][player][0];
}

const char *ship_settings_name_value(const ShipGame *game, unsigned player)
{
    return player ? game->entry.local_p2_name : game->entry.local_p1_name;
}

bool ship_settings_name_step(char name[9], unsigned column, int direction)
{
    if (column >= 8 || !direction) return false;
    /* The retail name alphabet, excluding the editor's Done/Erase controls. */
    static const char alphabet[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ123456789";
    enum { CHARACTERS = sizeof alphabet - 1 };
    size_t length = strlen(name);
    const char *old = column < length ? strchr(alphabet, name[column]) : NULL;
    const unsigned index = old ? (unsigned)(old - alphabet) : 0;
    if (column >= length) {
        memset(name + length, ' ', column - length);
        length = column + 1;
    }
    name[column] = alphabet[(index + (direction < 0 ? CHARACTERS - 1 : 1)) % CHARACTERS];
    while (length && name[length - 1] == ' ') --length;
    memset(name + length, 0, 9 - length);
    return true;
}

void ship_settings_name_set(ShipGame *game, unsigned player, const char name[9])
{
    memcpy(player ? game->entry.local_p2_name : game->entry.local_p1_name, name, 9);
    const int32_t racer = player ? race_secondary_racer_index : race_primary_racer_index;
    if (racer >= 0 && racer < (int32_t)(sizeof game->frontend.player_names / sizeof *game->frontend.player_names))
        memcpy(game->frontend.player_names[racer], name, 9);
    ship_challenge_encode(&frontend_code_state, (const uint8_t *)name,
                          player ? frontend_code_state.p2_name_indices : frontend_code_state.p1_name_indices);
}

/* Tag the folder's first playlist index in the persisted music selection. */
#define MUSIC_FOLDER_SHUFFLE (UINT32_C(1) << 31)

void ship_settings_original_read(const ShipGame *game, LinkOriginal *out)
{
    const RosterEntry *entry = &game->entry;
    *out = (LinkOriginal){.present = LINK_ORIGINAL_ALL};
    uint8_t *v = out->value;
    v[LINK_ORIGINAL_MUSIC_VOLUME] = (uint8_t)entry->music_volume;
    v[LINK_ORIGINAL_SFX_VOLUME] = (uint8_t)entry->sfx_volume;
    v[LINK_ORIGINAL_MONO] = entry->mono_audio != 0;
    const unsigned track = ship_game_music_selected(game);
    link_original_set_music_track(out, track ? track : game->music_folder >= 2 ?
                                  MUSIC_FOLDER_SHUFFLE | game->music_folder : 1);
    v[LINK_ORIGINAL_VIEW] = entry->camera_preset;
    v[LINK_ORIGINAL_OPPONENTS] = entry->configured_grid_size;
    v[LINK_ORIGINAL_WEAPONS] = entry->weapons_enabled != 0;
    v[LINK_ORIGINAL_CHECKPOINTS] = entry->checkpoints_enabled != 0;
    v[LINK_ORIGINAL_FLIP_TRACKS] = event_script_flags != 0;
    v[LINK_ORIGINAL_SPLIT_VERTICAL] = entry->split_vertical != 0;
    v[LINK_ORIGINAL_WIDESCREEN] = entry->widescreen != 0;
    v[LINK_ORIGINAL_OFFSET_X] = (uint8_t)entry->display_offset_x;
    v[LINK_ORIGINAL_OFFSET_Y] = (uint8_t)entry->display_offset_y;
    for (unsigned player = 0; player < 2; ++player) {
        memcpy(out->names[player], ship_settings_name_value(game, player), 9);
        out->names[player][8] = 0;
        for (unsigned row = 0; row < SHIP_CONTROL_OPTION_COUNT; ++row)
            out->buttons[player][row] = game->controls.action[controls[row].action][player][0];
    }
}

/* Values out of the menus' ranges are ignored, as a bad config line is. */
void ship_settings_original_apply(ShipGame *game, const LinkOriginal *in)
{
    RosterEntry *entry = &game->entry;
    const uint8_t *v = in->value;
    for (unsigned field = 0; field < LINK_ORIGINAL_VALUES; ++field) {
        if (!(in->present & (1u << field))) continue;
        const uint8_t value = v[field];
        switch (field) {
        case LINK_ORIGINAL_MUSIC_VOLUME: if (value <= 100) entry->music_volume = value; break;
        case LINK_ORIGINAL_SFX_VOLUME: if (value <= 100) entry->sfx_volume = value; break;
        case LINK_ORIGINAL_MONO: entry->mono_audio = value != 0; break;
        case LINK_ORIGINAL_MUSIC_TRACK: {
            const uint32_t track = link_original_music_track(in);
            if (track & MUSIC_FOLDER_SHUFFLE) {
                const unsigned folder = track & ~MUSIC_FOLDER_SHUFFLE;
                const ShipMusicTrack *anchor = ship_music_track(&game->playlist, folder);
                if (anchor && anchor->folder_first == folder) {
                    game->music_folder = folder;
                    ship_game_music_select(game, 0);
                    entry->saved_music_selection = 1; /* retail card has no folder shuffle */
                }
            } else if (track >= 1 && track <= game->playlist.count + 1) {
                ship_game_music_select(game, track);
                entry->saved_music_selection = entry->music_selection;
            }
            break;
        }
        case LINK_ORIGINAL_VIEW: if (value < 3) entry->camera_preset = value; break;
        case LINK_ORIGINAL_OPPONENTS:
            if (memchr(grids, value, sizeof grids)) entry->configured_grid_size = entry->entrant_count = value;
            break;
        case LINK_ORIGINAL_WEAPONS: entry->weapons_enabled = value != 0; break;
        case LINK_ORIGINAL_CHECKPOINTS: entry->checkpoints_enabled = value != 0; break;
        case LINK_ORIGINAL_FLIP_TRACKS: event_script_flags = value != 0; break;
        case LINK_ORIGINAL_SPLIT_VERTICAL: entry->split_vertical = value != 0; break;
        case LINK_ORIGINAL_WIDESCREEN: entry->widescreen = value != 0; break;
        case LINK_ORIGINAL_OFFSET_X: if (value <= 32) entry->display_offset_x = value; break;
        case LINK_ORIGINAL_OFFSET_Y: if (value >= 2 && value <= 34) entry->display_offset_y = value; break;
        }
    }
    for (unsigned player = 0; player < 2; ++player) {
        /* As ship_roster_defaults sets them: the entry and its challenge code. */
        if (in->present & (1u << (LINK_ORIGINAL_NAME + player))) {
            char *name = player ? entry->local_p2_name : entry->local_p1_name;
            memcpy(name, in->names[player], 8);
            name[8] = 0;
            ship_challenge_encode(&frontend_code_state, (const uint8_t *)name,
                                  player ? frontend_code_state.p2_name_indices : frontend_code_state.p1_name_indices);
        }
        for (unsigned row = 0; row < SHIP_CONTROL_OPTION_COUNT; ++row) {
            if (!(in->present & (1u << (LINK_ORIGINAL_BUTTON + player * 8 + row)))) continue;
            uint16_t *action = game->controls.action[controls[row].action][player];
            action[0] = action[2] = in->buttons[player][row];
        }
    }
}
