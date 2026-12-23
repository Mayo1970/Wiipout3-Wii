/* Retail MainFeLoop navigation. Game-code notice: src/game/UPSTREAM_NOTICE. */
#include "game_main.h"
#include "cheats.h"
#include "game_state.h"
#include "frontend_race.h"
#include "asset.h"
#include "frontend_state.h"
#include "sound_effects.h"
#include "scene_record.h"
#include "effects.h"
#include "scene_overlay.h"
#include <assert.h>
#include "race_selection.h"
#include "progression.h"
#include "record_name.h"
#include "resident_basics.h"
#include "sound_engine.h"
#include "sound_init.h"
#include <libetc.h>
#include "wipe/pad.h"
#include <stdio.h>
#include "ship_abort.h"
#include <string.h>

/* 800d4114: mode-dependent destinations, labels and controller options. */
static void frontend_destinations(ShipGame *game)
{
    ShipFrontendRuntime *front = &game->frontend;
    ShipFrontendMenuPage *pages = front->pages;
    const uint8_t role = race_link_mode;
    const bool extra = ship_cheats_mirror(game);
    if (front->screen == 20 && ship_asset_u16(pages[20].title + 0x44) != 11) {
        int16_t back = pages[3].selected == 6 ? 39 : 3;
        if (role < 2) back = role == 1 ? 41 : 40;
        ship_asset_put16(pages[20].title + 0x44, (uint16_t)back);
        ship_asset_put16(pages[20].items[2].retained + 0xe0, (uint16_t)back);
    }
    if (role < 2) {
        if (role == 1) {
            ship_asset_put16(pages[3].items[0].retained + 0xe0, 6);
            pages[3].items[4].enabled = 1;
            pages[3].items[0].enabled = 0;
            pages[12].items[1].enabled = pages[12].items[2].enabled = 0;
            pages[12].items[3].enabled = pages[12].items[6].enabled = 0;
            while (!pages[12].items[pages[12].selected].enabled) --pages[12].selected;
        } else {
            pages[12].items[6].enabled = extra;
            ship_asset_put16(pages[3].items[0].retained + 0xe0, 4);
            pages[3].items[4].enabled = 0;
            pages[3].items[0].enabled = 1;
        }
        pages[11].items[5].enabled = 0;
        while (!pages[11].items[pages[11].selected].enabled) --pages[11].selected;
    } else {
        ship_asset_put16(pages[3].items[0].retained + 0xe0, 43);
        pages[3].items[4].enabled = 0;
        pages[3].items[0].enabled = 1;
        strcpy((char *)pages[11].items[5].retained, (const char *)game->language.strings[121]);
        pages[11].items[5].enabled = 1;
        pages[12].items[1].enabled = pages[12].items[2].enabled = pages[12].items[3].enabled = 1;
        pages[12].items[6].enabled = extra;
        while (!pages[3].items[pages[3].selected].enabled) --pages[3].selected;
    }
    if (!(front->connected & 2)) {
        if (front->screen != 21) {
            pages[13].items[1].enabled = 0;
            if (pages[13].selected == 1) --pages[13].selected;
        }
        pages[31].items[1].enabled = 0;
        if (pages[31].selected == 1) --pages[31].selected;
        pages[2].selected = 0;
    } else {
        pages[13].items[1].enabled = pages[31].items[1].enabled = 1;
    }
    pages[31].items[0].enabled = ship_controller_actuators(&game->controller, 0) != 0;
    pages[31].items[1].enabled = ship_controller_actuators(&game->controller, 4) != 0;
}

static void frontend_sound(ShipGame *game, int32_t id)
{
    ship_sound_effect_play(&game->sound, &game->spatial, id, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
}

static int16_t frontend_target(const ShipFrontendMenuPage *page, int32_t item)
{
    return (int16_t)ship_asset_u16(page->items[item].retained + 0xe0);
}

/* The destination of the current screen's selected row. */
static int16_t frontend_chosen(const ShipFrontendRuntime *front)
{
    const ShipFrontendMenuPage *page = &front->pages[front->screen];
    return frontend_target(page, page->selected);
}

static _Noreturn void frontend_unported(const char *what, int32_t screen)
{
    fprintf(stderr, "[G] frontend: %s on screen %d is not implemented\n", what, (int)screen);
    abort();
}

ShipFrontendSelection ship_game_frontend_selection(const ShipFrontendMenuPage *pages)
{
    return (ShipFrontendSelection){
        .screen = pages[3].selected, .option = pages[39].selected,
        .link_option = pages[40].selected, .speed = pages[43].selected,
        .track = pages[5].selected, .challenge_track = pages[32].selected,
        .link_status = race_link_mode,
    };
}

extern const char challenge_alphabet_e[40], challenge_alphabet[40];

/* 800cce40: mode 1 stores MainFeLoop's card into the game settings, mode 0
 * loads the card from them; both reapply the sound setup. */
static void frontend_card_sync(ShipGame *game, int mode)
{
    RosterEntry *save = &game->entry;
    uint8_t *card = game->frontend.card;
    uint8_t stop;
    if (mode == 1) {
        stop = card[0x115];
        event_script_flags = stop;
        save->weapons_enabled = card[5];
        save->camera_preset = card[7];
        save->music_volume = (int16_t)ship_asset_u16(card + 8);
        save->card_word_0c = (int16_t)ship_asset_u16(card + 0xc);
        save->sfx_volume = (int16_t)ship_asset_u16(card + 0xa);
        save->card_word_0e = (int16_t)ship_asset_u16(card + 0xe);
        save->music_selection = save->saved_music_selection = card[0x10];
        save->mono_audio = card[0x12];
    } else {
        card[5] = save->weapons_enabled;
        card[7] = save->camera_preset;
        card[0x115] = event_script_flags;
        ship_asset_put16(card + 8, (uint16_t)save->music_volume);
        ship_asset_put16(card + 0xc, (uint16_t)save->card_word_0c);
        ship_asset_put16(card + 0xa, (uint16_t)save->sfx_volume);
        ship_asset_put16(card + 0xe, (uint16_t)save->card_word_0e);
        card[0x10] = save->music_selection;
        stop = save->saved_music_selection;
        if ((int8_t)stop != (int8_t)save->music_selection) save->music_selection = stop;
        card[0x12] = save->mono_audio;
    }
    game->sound_mode = save->mono_audio ? 1 : 2;
    /* 80137a0c's inherited stop mask is the byte left in a0. */
    ship_sound_engine_stop(&game->sound, &game->spatial, &game->sound_engine, stop);
    ship_sound_output_mode(&game->sound, game->sound_mode, (ShipSoundExternal){0});
    ship_sound_engine_start(&game->sound, &game->spatial, &game->sound_geometry, &game->sound_engine);
    ship_sound_cd_volume(&game->sound, (uint8_t)(save->music_volume * 255 / 100));
    ship_sound_master_volume(&game->sound, (uint8_t)save->sfx_volume, (uint8_t)save->sfx_volume);
    if (mode == 1) {
        save->split_vertical = card[0x10e];
        save->widescreen = card[0x10f];
        card[0x110] = save->configured_grid_size = save->entrant_count = card[0x111];
        save->checkpoints_enabled = card[0x112];
        save->p1_rumble_enabled = card[0x113];
        save->p2_rumble_enabled = card[0x114];
        strcpy(save->local_p1_name, (const char *)card + 0xa0);
        strcpy(save->local_p2_name, (const char *)card + 0xa9);
    } else {
        card[0x10e] = save->split_vertical;
        card[0x10f] = save->widescreen;
        ship_asset_put16(card, (uint16_t)save->display_offset_x);
        ship_asset_put16(card + 2, (uint16_t)save->display_offset_y);
        save->entrant_count = card[0x110] = card[0x111] = save->configured_grid_size;
        card[0x112] = save->checkpoints_enabled;
        card[0x113] = save->p1_rumble_enabled;
        card[0x114] = save->p2_rumble_enabled;
        strcpy((char *)card + 0xa0, save->local_p1_name);
        strcpy((char *)card + 0xa9, save->local_p2_name);
    }
}

/* 800caaa0: screen 12's second-player row, then directions 2/3 cycle the
 * selected row's card byte. Navigation still runs. */
static void frontend_game_setup(ShipGame *game, const ShipMenuInput *input)
{
    ShipFrontendRuntime *front = &game->frontend;
    ShipFrontendMenuPage *pages = front->pages;
    uint8_t *card = front->card;
    pages[12].items[5].enabled = (front->connected & 1) && (front->connected & 2) &&
                                 (race_link_mode == 2 || pages[3].selected == 6);
    const int step = ship_menu_input(input, 2) ? 1 : ship_menu_input(input, 3) ? 2 : 0;
    if (!step) return;
    switch (pages[12].selected) {
    case 0:
        frontend_sound(game, 6);
        if (step == 1) card[7] = card[7] ? card[7] - 1 : 2;
        else if (++card[7] >= 3) card[7] = 0;
        break;
    case 1: {
        static const uint8_t grid[] = {1, 4, 8, 12};
        frontend_sound(game, 6);
        for (unsigned i = 0; i < sizeof grid; ++i)
            if (card[0x111] == grid[i]) {
                card[0x111] = grid[(i + (step == 1 ? 3 : 1)) % sizeof grid];
                break;
            }
        break;
    }
    case 2: frontend_sound(game, 6); card[5] ^= 1; break;
    case 3: frontend_sound(game, 6); card[0x112] ^= 1; break;
    case 6: frontend_sound(game, 6); card[0x115] ^= 1; break;
    default: break;
    }
}

/* 800c7010: one step on press, then every third tick after the initial delay.
 * Screen 26 has just one selectable row: left/right edit it, confirm advances. */
static void frontend_eliminator_target(ShipGame *game)
{
    ShipFrontendRuntime *front = &game->frontend;
    ShipFrontendMenuItem *item = &front->pages[26].items[0];
    const uint8_t *pad = race_primary_racer->pad_sample;
    const int axis = ship_asset_u16(pad) == 0x7300 ? pad[6] - 128 : 0;
    const uint16_t held = race_primary_racer->held_pad_buttons;
    for (unsigned left = 0; left < 2; ++left) {
        int8_t *ticks = &front->eliminator_repeat[left];
        const bool pressing = left ? (held & PAD_LEFT) || axis <= -93 : (held & PAD_RIGHT) || axis >= 93;
        if (!pressing) *ticks = -10;
        if (left ? item->value <= 1 : item->value >= 99) continue;
        const bool repeat = pressing && (++*ticks == -9 || *ticks == 3);
        if (*ticks == 3) *ticks = 0;
        if (repeat) {
            item->value += left ? -1 : 1;
            frontend_sound(game, 6);
        }
    }
}

/* Retail code 13 in 80100094 plays both reward movies without leaving the
 * frontend. The reset invalidates the menu frame being built. */
static void frontend_movie_cheat(ShipGame *game)
{
    ShipFrontendRuntime *front = &game->frontend;
    ship_game_music_fade(game);
    ship_frame_reset(&game->frame);
    front->skip_present = 1;
    VSync(4);
    frontend_sound(game, 7);
    ship_game_movie_cheat(game);
    front->scene_flags = 0;
    VSync(4);
    VSync(4);
    ship_sound_cd_volume(&game->sound, (uint8_t)(game->entry.music_volume * 255 / 100));
    front->presentation_mode = 2;
    front->name_flash = true;
}

/* 800d4538: screen 36 edits page 12's selected player name (row 4 first,
 * row 5 second) through 801006e4 as player -1, then returns to 12 the
 * frame after a commit or cancel. The editor draws after 800d4d04. */
static void frontend_name_entry(ShipGame *game, const ShipMenuInput *input)
{
    ShipFrontendRuntime *front = &game->frontend;
    ShipFrontendMenuPage *pages = front->pages;
    if (pages[36].selected != 0) {
        front->screen = 12;
        pages[36].selected = 0;
        return;
    }
    if (!((ship_frontend_return(2, front->screen, pages[13].selected, pages[12].selected) && (front->connected & 2)) ||
          ship_frontend_return(1, front->screen, pages[13].selected, pages[12].selected)))
        return;
    const int16_t mode = pages[12].selected;
    if (mode != 4 && mode != 5) abort();
    /* The editor runs after the frame's draw, which fast menus reorder. */
    assert(!(game->port_settings.values.flags & LINK_SETTINGS_FAST_MENU));
    ShipExtendedTextRenderer *text = &game->fonts.renderer;
    ShipTextRenderer basic = text->base;
    basic.next = (POLY_FT4 *)game->renderer.packets;
    const ShipMenuText menu = {
        .text = &basic, .messages = (const uint8_t *const *)game->language.strings,
        .link_mode = race_split_screen, .font_override = front->quit,
    };
    const uint8_t *codes[15];
    for (unsigned i = 0; i < 15; ++i)
        codes[i] = ship_executable_at(&game->executable,
                                      ship_executable_word(&game->executable, 0x80173a3c + i * 4), 9);
    ShipRecordName name = {
        .menu = &menu, .input = input, .racers = race_racers,
        .entry = &frontend_code_state, .profile = &player_profile, .cheats = &race_cheat_flags,
        .repeat = &game->race.results.name_repeat, .renderer = &game->renderer,
        .sound = &game->sound, .spatial = &game->spatial, .last_character = 37,
        .alphabet = (const uint8_t *)challenge_alphabet_e,
        .commit_alphabet = (const uint8_t *)challenge_alphabet,
        .alphabet_size = 38, .commit_size = 38, .codes = codes,
        .prompt = text, .shade = game->text_shade,
    };
    static const ShipNameField field = {
        .x = 40, .y = 95, .prompt_y = 136, .selected_color = 16, .color = 15,
        .scene = 13, .prompt_color = 12, .allow_cancel = true,
    };
    const int32_t result = ship_name_edit(&name, mode == 4 ? race_primary_racer : race_secondary_racer, -1, &field);
    game->renderer.packets = (uint8_t *)basic.next;
    game->frame.primitive_count = (int32_t)(text->base.next - game->text_packets) - game->frame.primitive_base;
    if (result) {
        if (name.movie_cheat) frontend_movie_cheat(game);
        frontend_sound(game, 7);
        if (result == 1) {
            CodeState *c = &frontend_code_state;
            memcpy(mode == 4 ? c->p1_name_indices : c->p2_name_indices, c->edit_indices, 8);
            ship_challenge_characters((const uint8_t *)challenge_alphabet, c->edit_indices,
                                      front->card + (mode == 4 ? 0xa0 : 0xa9));
        }
        ++pages[36].selected;
    }
    if (++frontend_code_state.name_entry_ticks >= 17) {
        frontend_code_state.name_entry_ticks = 0;
        frontend_code_state.name_entry_phase = (frontend_code_state.name_entry_phase + 1) & 1;
    }
}

/* 800c3f58 over the live menu, roster, challenge/championship and slot owners. */
static void frontend_race_start(ShipGame *game)
{
    ShipExecutableData *exe = &game->executable;
    const ShipFrontendRaceStart start = {
        .pages = game->frontend.pages, .tracks = ship_executable_at(exe, 0x8017be44, 4),
        .font_selection = ship_executable_at(exe, 0x80175794, 2),
        .font_value = ship_executable_at(exe, 0x80175778, 1),
        .class_ranges = ship_executable_at(exe, 0x80175ca0, 11), .challenge = &game->challenge,
        .tallies = game->challenge_tallies, .league = game->league, .link_status = &race_link_mode,
        .link = race_link_enabled, .phase = &race_phase, .roster_ready = &race_roster_ready,
        .split = &race_split_screen, .primary = &race_primary_racer_index, .secondary = &race_secondary_racer_index,
        .class_index = &racer_class_index,
        .settings = &game->port_settings.values,
    };
    ship_frontend_race_start(&start, &game->entry);
    const ShipTrial *trial = &game->frontend.trial;
    if (trial->loaded) {
        game->entry.track_id = trial->track;
        game->entry.ship_class_pool[0] = trial->ship;
        game->entry.track_group = trial->track >= 15 ? 0 : 1;
    }
    if (race_phase == 1 && getenv("SHIP3OUT_TRIALS")) {
        char name[64];
        ship_frontend_save_name(game->entry.speed_class, game->entry.track_id - 1, game->entry.ship_class_pool[0], name);
        ship_frontend_save_header(game->frontend.trial.header, name, game->frontend.icon, false);
    }
}

/* MainFeLoop's attract movie (800dc0b0 at phase 5). Retail first runs CD init
 * 80138188 while 8017627c is clear: CD-controller commands only, and nothing
 * else reads the flag; G streams the extracted file without a CD controller. */
static void frontend_attract_movie(ShipGame *game)
{
    ShipFrontendRuntime *front = &game->frontend;
    ship_game_music_fade(game);
    ship_frame_reset(&game->frame);
    front->skip_present = 1;
    if (ship_game_movie(game, 1)) {
        frontend_sound(game, 7);
        front->attract_phase = 0;
        front->attract_movie = 0;
        front->screen = front->attract_return;
    }
    front->presentation_mode = 2;
    ship_sound_cd_volume(&game->sound, (uint8_t)(game->entry.music_volume * 255 / 100));
    front->scene_flags = 0;
    front->attract_deadline = (int32_t)((uint32_t)front->clock + 20000u);
}

/* MainFeLoop after 800d4d04 (800dcfd0..800dd9f0): screen handlers, row
 * navigation, confirm/cancel, the start screen and attract accounting. */
void ship_game_frontend_input(ShipGame *game)
{
    ShipFrontendRuntime *front = &game->frontend;
    ShipFrontendMenuPage *pages = front->pages;
    switch (front->screen) {
    case 14: case 15: case 16: case 17: case 18: case 21: case 23: case 24:
    case 25: case 30: case 34: case 42:
        frontend_unported("screen handler", front->screen);
    default:
        break;
    }
    ShipMenuInput input = {
        .racers = race_racers,
        .selected = ship_frontend_return(2, front->screen, pages[13].selected,
                                         pages[12].selected) ? race_secondary_racer : race_primary_racer,
        .countdown = &race_countdown_state, .count = race_racer_count, .primary = race_primary_racer_index,
        .frontend = (uint8_t)front->menu_input, .repeat = front->input_latched,
        .analog = &front->input_pending,
    };
    ship_menu_take_tap(&input, &front->menu_tap);
    const int update = game->port_settings.update;
    if (update && front->screen != 1) {
        const int tap = ship_menu_tapped_row(input.tap, SHIP_MENU_UPDATE);
        unsigned command = 0;
        if (update == UPDATE_DUE) command = LINK_UPDATE_CHECK;
        else if (update == UPDATE_FAILED) {
            if (tap == 0 || ship_menu_input(&input, 4) || ship_menu_input(&input, 5) || ship_menu_input(&input, 6))
                command = LINK_UPDATE_DISMISS;
        } else if (update == UPDATE_CONSENT || update > 0) {
            if (tap == 0 || tap == 1) front->update_yes = tap == 1;
            const bool back = ship_menu_input(&input, 4);
            if (back || tap >= 0 || ship_menu_input(&input, 5) || ship_menu_input(&input, 6)) {
                const bool yes = !back && front->update_yes;
                command = update > 0 ? (yes ? LINK_UPDATE_INSTALL : LINK_UPDATE_DISMISS)
                                     : (yes ? LINK_UPDATE_ENABLE : LINK_UPDATE_DISABLE);
            } else if (ship_menu_input(&input, 0) || ship_menu_input(&input, 1)) front->update_yes = !front->update_yes;
        }
        if (command) {
            game->port_settings.input_command = (LinkInputCommand){.op = command};
            front->update_yes = false;
        }
        front->scene_flags = 0;
        front->attract_deadline = front->idle_deadline = (int32_t)((uint32_t)front->clock + 20000u);
        return;
    }
    ShipRecordingBrowser *browser = &front->recordings;
    if (front->screen == 22 || browser->open) {
        ShipTrial *trial = &front->trial;
        const size_t count = browser->open ? browser->count : trial->count;
        size_t *selected = browser->open ? &browser->selected : &trial->selected;
        size_t *focus = browser->open ? &browser->focus : &trial->focus;
        unsigned *delete_choice = browser->open ? &browser->delete_choice : &trial->delete_choice;
        const char **notice = browser->open ? &browser->notice : &trial->notice;
        const bool confirm = ship_menu_input(&input, 5) || ship_menu_input(&input, 6);
        const bool cancel = ship_menu_input(&input, 4);
        const bool left = ship_menu_input(&input, 2);
        const bool right = ship_menu_input(&input, 3);
        const bool up = ship_menu_input(&input, 0);
        const bool down = ship_menu_input(&input, 1);
        const bool prev = ship_menu_input(&input, 10);
        const bool next = ship_menu_input(&input, 11);
        if (*delete_choice) {
            if (cancel || confirm) {
                if (!cancel && *delete_choice == SHIP_TRIAL_DELETE_YES) {
                    if (browser->open) ship_recording_browser_delete(browser);
                    else ship_trial_delete(trial);
                }
                *delete_choice = SHIP_TRIAL_DELETE_CLOSED;
                frontend_sound(game, 7);
            } else if (left || right || up || down) {
                *delete_choice = *delete_choice == SHIP_TRIAL_DELETE_NO ?
                    SHIP_TRIAL_DELETE_YES : SHIP_TRIAL_DELETE_NO;
                frontend_sound(game, 22);
            }
        } else if (cancel || (confirm && *selected == count)) {
            frontend_sound(game, 7);
            if (browser->open) {
                ship_recording_browser_close(browser);
                front->scene_flags = 0;
                front->attract_deadline = (int32_t)((uint32_t)front->clock + 20000u);
            } else {
                front->screen = 33;
                ship_trial_close(trial);
                trial->notice = NULL;
            }
        } else if (*selected < count && ship_menu_input(&input, 9)) {
            *delete_choice = SHIP_TRIAL_DELETE_NO;
            *notice = NULL;
            frontend_sound(game, 7);
        } else if (count && (left || right || up || down || prev || next)) {
            if (down) *selected = count;
            else if (up || *selected == count) *selected = *focus;
            else if (prev) *selected = *selected > SHIP_TRIAL_JUMP ? *selected - SHIP_TRIAL_JUMP : 0;
            else if (next) {
                const size_t i = *selected + SHIP_TRIAL_JUMP;
                *selected = i < count ? i : count - 1;
            } else if (left && *selected) --*selected;
            else if (right && *selected + 1 < count) ++*selected;
            if (*selected < count) *focus = *selected;
            frontend_sound(game, 22);
            *notice = NULL;
        } else if (confirm) {
            if (browser->open) {
                frontend_sound(game, 7);
                browser->notice = NULL;
                browser->request = true;
            } else if (!ship_trial_load(trial)) trial->notice = "INVALID TRIAL FILE";
            else {
                frontend_sound(game, 7);
                pages[3].selected = 1;
                pages[4].selected = trial->speed;
                frontend_race_start(game);
                front->quit = 1;
            }
        }
        return;
    }
    if (front->quit_prompt != SHIP_QUIT_CLOSED) {
        const int target = ship_menu_tapped_row(input.tap, SHIP_MENU_QUIT);
        if (target == 0 || target == 1) {
            front->quit_prompt = target ? SHIP_QUIT_YES : SHIP_QUIT_NO;
            input.touch_confirm = 6;
        }
        if (ship_menu_input(&input, 4)) {
            frontend_sound(game, 7);
            front->quit_prompt = SHIP_QUIT_CLOSED;
        } else if (ship_menu_input(&input, 5) || ship_menu_input(&input, 6)) {
            frontend_sound(game, 7);
            if (front->quit_prompt == SHIP_QUIT_YES) front->quit = SHIP_FRONTEND_EXIT;
            front->quit_prompt = SHIP_QUIT_CLOSED;
        } else if (ship_menu_input(&input, 0) || ship_menu_input(&input, 1)) {
            frontend_sound(game, 22);
            front->quit_prompt = front->quit_prompt == SHIP_QUIT_NO ? SHIP_QUIT_YES : SHIP_QUIT_NO;
        }
        /* Don't let attract mode interrupt the prompt or start as it closes. */
        front->scene_flags = 0;
        front->attract_deadline = front->idle_deadline = (int32_t)((uint32_t)front->clock + 20000u);
        return;
    }
    const bool menu_back = (game->port_settings.values.flags & LINK_SETTINGS_MENU_BACK) != 0;
    if (menu_back && (front->screen <= 1 || front->screen == 3) && ship_menu_input(&input, 4)) {
        frontend_sound(game, 7);
        front->quit_prompt = SHIP_QUIT_NO;
        return;
    }
    if (front->screen == 28 || front->screen == 29) {
        ShipFrontendMenuPage *page = &pages[front->screen];
        if (ship_menu_input(&input, 4)) {
            frontend_sound(game, 7);
            front->screen = 27;
        } else {
            const int step = ship_menu_input(&input, 2) ? -1 : ship_menu_input(&input, 3) ? 1 : 0;
            if (step) {
                int track = ship_asset_u16(page->title + 0x4a);
                do {
                    track = (track + 22 + step) % 22;
                } while (track >= 8 && track < 14 &&
                         (front->screen == 29 || !pages[32].items[track - 8].enabled));
                ship_asset_put16(page->title + 0x4a, (uint16_t)track);
                frontend_sound(game, 6);
            }
        }
        return;
    }
    ShipPortSettings *settings = &game->port_settings;
    const bool categories = (settings->values.flags & LINK_SETTINGS_CATEGORIES) != 0;
    if (front->screen == 11 && (categories || settings->open)) {
        const ShipSettingsPage section = categories
            ? (settings->open ? settings->page : SHIP_SETTINGS_OPTIONS) : SHIP_SETTINGS_LEGACY;
        const ShipSettingsAction action = ship_port_settings_input(game, section, &input, false);
        if (action == SHIP_SETTINGS_BACK || action == SHIP_SETTINGS_NAME_MOVIES) {
            if (action == SHIP_SETTINGS_NAME_MOVIES) frontend_movie_cheat(game);
            const ShipSettingsPage parent = ship_settings_parent(section);
            if (parent != SHIP_SETTINGS_OPTIONS) {
                settings->page = parent;
            } else if (settings->open) {
                settings->open = false;
                settings->row = 0;
            } else {
                front->screen = (int16_t)ship_asset_u16(pages[11].title + 0x44);
                if (front->screen == 3) {
                    front->attract_deadline = (int32_t)((uint32_t)front->clock + 20000u);
                    front->replay_names[0][0] = front->replay_names[1][0] = 0;
                    front->replay_state = 0;
                }
            }
        } else if (action == SHIP_SETTINGS_PLAY_MOVIES) {
            frontend_movie_cheat(game);
        } else if (action == SHIP_SETTINGS_RECORDS || action == SHIP_SETTINGS_LOAD_SAVE) {
            front->screen = action == SHIP_SETTINGS_RECORDS ? 27 : 20;
            ShipFrontendMenuPage *next = &pages[front->screen];
            next->selected = 0;
            ship_asset_put16(next->title + 0x44, 11);
            if (front->screen == 20) {
                front->save_status = SHIP_SAVE_NONE;
                front->save_confirm = false;
                ship_asset_put16(next->items[2].retained + 0xe0, 11);
            }
        }
        if (front->screen != 11) {
            const ShipFrontendMenuPage *next = &pages[front->screen];
            ship_frame_color(&game->frame, next->tail[4], next->tail[5], next->tail[6]);
            front->fade = 2046;
        }
        return;
    }
    if (front->screen == 20 && front->save_confirm) {
        if (ship_menu_input(&input, 4)) {
            frontend_sound(game, 7);
            front->save_confirm = false;
        } else if (ship_menu_input(&input, 5)) {
            frontend_sound(game, 7);
            front->save_status = ship_game_save(game, true);
            front->save_confirm = false;
        }
        return;
    }
    if (front->screen == 36) {
        frontend_name_entry(game, &input);
        front->dialog = (int32_t)((uint32_t)front->dialog + 1u);
        return;
    }
    ShipFrontendMenuPage *page = &pages[front->screen];
    const int16_t count = (int16_t)ship_asset_u16(page->title + 0x42);
    assert(count > 0 && count <= 16);
    const int target = ship_menu_tapped_row(input.tap, front->screen + 1);
    if (front->screen == 0 && target == 0) input.touch_confirm = 7;
    else if (target >= 0 && target < count && page->items[target].enabled) {
        if (page->selected != target && front->screen >= 4 && front->screen <= 7) front->dialog = 0;
        page->selected = target;
        input.touch_confirm = 6;
    }
    if (front->screen == 12) frontend_game_setup(game, &input);
    if (front->screen == 26) frontend_eliminator_target(game);
    /* 800c63e4: screen 31's vibration rows flip MainFeLoop's card byte
     * 0x113 + row on directions 3/2; the exit row's confirm and directions
     * 0/1 only click. Navigation still runs. */
    if (front->screen == 31) {
        const int16_t row = pages[31].selected;
        if (row < 2) {
            if (ship_menu_input(&input, 3) || ship_menu_input(&input, 2)) {
                frontend_sound(game, 6);
                front->card[0x113 + row] ^= 1;
            }
        } else if (ship_menu_input(&input, 5)) {
            frontend_sound(game, 7);
        }
        if (ship_menu_input(&input, 0) || ship_menu_input(&input, 1)) frontend_sound(game, 22);
    }
    bool changed = false, pressed = false;
    if (front->screen == 6 || front->screen == 7) {
        const ShipFrontendSelection selection = ship_game_frontend_selection(pages);
        ship_executable_at(&game->executable, 0x8017be44, 4)[ship_frontend_mode(&selection)] = (uint8_t)pages[5].selected;
        if (ship_menu_input(&input, 5)) frontend_sound(game, 7);
    }
    front->dialog = (int32_t)((uint32_t)front->dialog + 1u);

    int enabled = 0;
    for (int i = 0; i < count; ++i) enabled += page->items[i].enabled != 0;
    const uint8_t directions = page->title[2];
    /* Screens 4..7 step only to an adjacent enabled row. Elsewhere retail's
     * scans run on past either end of the rows; any stop there wraps. */
    const bool adjacent = front->screen >= 4 && front->screen <= 7;
    if (((directions & 2) && ship_menu_input(&input, 3)) ||
        ((directions & 4) && ship_menu_input(&input, 1))) {
        if (adjacent) {
            if (page->selected + 1 < count && page->items[page->selected + 1].enabled) {
                ++page->selected;
                front->dialog = 0;
                frontend_sound(game, 22);
            }
        } else {
            const int16_t prev = page->selected++;
            while (page->selected < count && !page->items[page->selected].enabled) ++page->selected;
            if (page->selected >= count) page->selected = 0;
            if (enabled >= 2) frontend_sound(game, 22);
            if (!page->items[page->selected].enabled) page->selected = prev;
        }
    }
    if (((directions & 2) && ship_menu_input(&input, 2)) ||
        ((directions & 4) && ship_menu_input(&input, 0))) {
        if (adjacent) {
            if (page->selected - 1 >= 0 && page->items[page->selected - 1].enabled) {
                --page->selected;
                front->dialog = 0;
                frontend_sound(game, 22);
            }
        } else {
            --page->selected;
            while (page->selected >= 0 && !page->items[page->selected].enabled) --page->selected;
            if (page->selected < 0) page->selected = count - 1;
            while (!page->items[page->selected].enabled) {
                assert(page->selected > 0);
                --page->selected;
            }
            if (enabled >= 2) frontend_sound(game, 22);
        }
    }
    frontend_destinations(game);
    const bool player_menu = link_player_menu(settings->values.input_devices);
    bool confirm = ship_menu_input(&input, 5);
    if (player_menu) {
        const uint16_t pressed_pad = race_primary_racer->pressed_pad_buttons;
        if (front->screen == SHIP_FRONTEND_SINGLE_MENU && page->items[SHIP_FRONTEND_SPLIT_ROW].enabled &&
            (pressed_pad & PAD_R1)) {
            page->selected = SHIP_FRONTEND_SPLIT_ROW;
            confirm = true;
        } else if (front->screen == SHIP_FRONTEND_SPLIT_MENU && (pressed_pad & PAD_L1)) {
            page->selected = SHIP_FRONTEND_SINGLE_ROW;
            confirm = true;
        }
    }

    if (confirm) {
        if (front->screen == 20 && pages[20].selected < 2) {
            frontend_sound(game, 7);
            const bool save = pages[20].selected == 1;
            if (save && ship_game_save_exists()) front->save_confirm = true;
            else front->save_status = ship_game_save(game, save);
            return;
        }
        if (front->screen == 11 && pages[11].selected == SHIP_PORT_SETTINGS_FRONT_ROW &&
            game->port_settings.values.flags & LINK_SETTINGS_ENABLED) {
            game->port_settings.open = true;
            frontend_sound(game, 7);
            return;
        }
        if (front->screen == 10) frontend_sound(game, 7);
        if (frontend_chosen(front) == 36) {
            const int16_t mode = pages[12].selected;
            if (mode == 4 || mode == 5) {
                ship_challenge_encode(&frontend_code_state, front->card + (mode == 4 ? 0xa0 : 0xa9), frontend_code_state.flags);
                strcpy((char *)pages[36].items[0].retained,
                       (const char *)game->language.strings[mode == 4 ? 0x3ec / 4 : 0x3f0 / 4]);
            }
        }
        if (frontend_chosen(front) == 30) frontend_unported("link start", front->screen);
        if (front->screen == 4) {
            const int16_t mode = pages[3].selected, option = pages[39].selected;
            const int16_t link = pages[40].selected;
            const uint8_t role = race_link_mode;
            int16_t next = 5;
            if ((mode == 3 && role == 2) || (link == 2 && role == 0) ||
                (mode == 6 && option == 2 && role == option)) {
                next = 6;
            } else if (((mode == 5 || (mode == 6 && option == 3)) && role == 2) || (link == 3 && role == 0)) {
                next = 32;
                while (!pages[32].items[pages[32].selected].enabled) {
                    assert(pages[32].selected < 15);
                    ++pages[32].selected;
                }
            }
            for (int i = 0; i < 4; ++i) ship_asset_put16(pages[4].items[i].retained + 0xe0, (uint16_t)next);
        }
        if (front->screen == 1) {
            pressed = true;
            game->display_mode = pages[1].selected;
            ship_language_select(&game->language, (uint32_t)game->display_mode);
            ship_game_frontend_pages_refresh(game);
            if (settings->values.flags & LINK_SETTINGS_GAME_MENU) {
                settings->values.flags = (settings->values.flags & ~LINK_SETTINGS_LANGUAGE_MASK) |
                    ((uint32_t)(game->display_mode + 1) << LINK_SETTINGS_LANGUAGE_SHIFT);
                settings->changed = true;
            }
        }
        if (frontend_chosen(front) == 9) {
            pages[9].selected = 0;
            while (pages[9].selected + 1 < 8 && pages[9].items[pages[9].selected + 1].enabled) ++pages[9].selected;
        }
        if (frontend_chosen(front) == 10) {
            ShipRaceSetup race = ship_game_race_owners(game);
            const ShipFrontendSelection selection = ship_game_frontend_selection(pages);
            ship_frontend_challenge_start(&race, &game->entry, pages, &selection);
            race_phase = race.phase;
            race_link_mode = race.link_status;
        }
        if (frontend_chosen(front) == 6) {
            for (int i = 0; i < 8; ++i)
                ship_asset_put16(pages[6].items[i].retained + 0xe0, pages[3].selected == 6 ? 7 : 127);
            while (!pages[6].items[pages[6].selected].enabled && pages[6].selected > 0) --pages[6].selected;
        }
        if (frontend_chosen(front) == 5) {
            while (!pages[5].items[pages[5].selected].enabled) {
                assert(pages[5].selected > 0);
                --pages[5].selected;
            }
        }
        if (frontend_chosen(front) == 4 && pages[3].selected == 3)
            while (!pages[5].items[pages[5].selected].enabled && pages[5].selected > 0) --pages[5].selected;
        const int16_t chosen = frontend_chosen(front);
        if (chosen == LINK_SCREEN_RECORDINGS) {
            ship_recording_browser_list(browser);
            frontend_sound(game, 7);
            return;
        }
        if (chosen == SHIP_FRONTEND_EXIT) {
            frontend_sound(game, 7);
            if (menu_back) front->quit_prompt = SHIP_QUIT_NO;
            else front->quit = SHIP_FRONTEND_EXIT;
            return;
        }
        if (chosen == 12 || chosen == 16 || chosen == 31 || (chosen == 17 && front->screen != 18))
            frontend_card_sync(game, 0);
        if (chosen == 14) memcpy(front->card + 0x34, front->controls, sizeof front->controls);
        if (chosen == 15) frontend_unported("analog calibration", front->screen);
        if (chosen == 11 && (front->screen == 19 || front->screen == 40 || front->screen == 41 ||
                             front->screen == 3 || front->screen == 39)) {
            ship_asset_put16(pages[11].title + 0x44, (uint16_t)front->screen);
            const unsigned exit = ship_asset_u16(pages[11].title + 0x42) - 1;
            ship_asset_put16(pages[11].items[exit].retained + 0xe0, (uint16_t)front->screen);
        }
        /* Screens 16/17/18/37 stop at the handler check above, and 36 is
         * handled there, so their confirm branches are unreachable. */
        if ((front->screen == 12 && pages[12].selected == 7) || (front->screen == 16 && pages[16].selected == 4) ||
            (front->screen == 17 && pages[17].selected == 4) || (front->screen == 31 && pages[31].selected == 2)) {
            frontend_card_sync(game, 1);
            frontend_sound(game, 7);
            changed = true;
            front->screen = (int16_t)ship_asset_u16(pages[front->screen].title + 0x44);
        } else if (chosen == 127) {
            if (race_link_mode != 2) {
                front->link_selection = 0;
                changed = true;
                front->screen = 30;
            } else {
                front->quit = 1;
                frontend_race_start(game);
            }
        } else if (chosen != 999) {
            const int32_t screen = front->screen;
            page = &pages[screen];
            if ((uint32_t)screen >= 2 && screen != 14 && screen != 19 && chosen != 3 &&
                strcmp((const char *)page->items[page->selected].retained, front->profile) != 0 && screen != 34)
                ship_asset_put16(pages[chosen].title + 0x44, (uint16_t)screen);
            else if (screen == 1)
                front->attract_deadline = (int32_t)((uint32_t)front->clock + 20000u);
            front->screen = chosen;
            if (chosen == 26)
                front->eliminator_repeat[0] = front->eliminator_repeat[1] = -10;
            if (player_menu && screen == SHIP_FRONTEND_SPLIT_MENU && chosen == SHIP_FRONTEND_SINGLE_MENU) {
                page->selected = 0;
                pages[SHIP_FRONTEND_SINGLE_MENU].selected = 0;
            }
            if (chosen == 28 || chosen == 29) ship_asset_put16(pages[chosen].title + 0x4a, 0);
            if (chosen == 20) {
                front->save_status = SHIP_SAVE_NONE;
                front->save_confirm = false;
                pages[20].selected = 0;
                ship_asset_put16(pages[20].items[2].retained + 0xe0, (uint16_t)screen);
            }
            if (chosen == 22) ship_trial_list(&front->trial);
            const bool both = (front->connected & 3) == 3;
            pages[3].items[6].enabled = pages[12].items[5].enabled = both;
            frontend_sound(game, 7);
            changed = true;
        }
    }
    /* Cancel is evaluated against the current page, including after confirm. */
    if (ship_menu_input(&input, 4)) {
        if (front->screen == 18) frontend_unported("screen cancel", front->screen);
        const int16_t back = (int16_t)ship_asset_u16(pages[front->screen].title + 0x44);
        if (!(back == 2 && (front->connected & 1) && !(front->connected & 2)) && back != 999) {
            if (front->screen == 16) frontend_unported("screen cancel", front->screen);
            frontend_sound(game, 7);
            changed = true;
            front->screen = back;
            if (front->screen == 3) {
                front->attract_deadline = (int32_t)((uint32_t)front->clock + 20000u);
                front->replay_names[0][0] = front->replay_names[1][0] = 0;
                front->replay_state = 0;
            }
        }
    }
    if (front->screen == 1 && front->clock > front->idle_deadline) {
        page = &pages[1];
        front->screen = frontend_target(page, page->selected);
        frontend_sound(game, 22);
        front->attract_deadline = (int32_t)((uint32_t)front->clock + 20000u);
        game->display_mode = page->selected;
        ship_language_select(&game->language, (uint32_t)game->display_mode);
        ship_game_frontend_pages_refresh(game);
    } else if (front->screen == 0 && front->clock > front->attract_deadline) {
        if (front->attract_shown == 1) {
            front->attract_return = 0;
            front->attract_phase = front->attract_shown;
        }
    } else if (!pressed && front->screen == 0 && (ship_menu_input(&input, 6) || ship_menu_input(&input, 5))) {
        /* Retail starts no transition fade here. */
        front->screen = 3;
        front->attract_deadline = (int32_t)((uint32_t)front->clock + 20000u);
        frontend_sound(game, 7);
        front->attract_shown = 0;
    }
    if (changed) {
        const ShipFrontendMenuPage *next = &pages[front->screen];
        ship_frame_color(&game->frame, next->tail[4], next->tail[5], next->tail[6]);
        front->fade = 2046;
    }
    if (front->screen == 2 || front->screen == 3 || front->screen == 37 || front->screen == 0) {
        const Racer *racer = race_primary_racer;
        bool active = racer->held_pad_buttons != 0 || input.touch_confirm != 0;
        if (racer->held_pad_kind == 3) {
            if (ship_menu_input(&input, 2) || ship_menu_input(&input, 3) ||
                ship_menu_input(&input, 0) || ship_menu_input(&input, 1)) active = true;
        } else if (front->pads[0].type != 0x2300 && racer->held_pad_kind == 2 &&
                   (racer->target_19 >= 31 || racer->target_1a < 120 || racer->target_1a >= 167)) {
            active = true;
        }
        if (active) {
            front->scene_flags = 0;
            front->attract_deadline = (int32_t)((uint32_t)front->clock + 20000u);
            if (front->attract_phase) {
                frontend_sound(game, 7);
                front->attract_phase = 0;
                front->attract_shown = 0;
                front->screen = front->attract_return;
                front->attract_movie = !front->attract_movie;
            }
        } else ++front->scene_flags;
        if (!front->attract_phase) {
            if (front->scene_flags == (front->attract_shown ? 375 : 750) && !race_link_enabled) {
                front->attract_phase = 1;
                front->attract_return = 0;
                front->scene_flags = 0;
                ship_asset_put16(pages[37].title + 0x44, 0);
                ship_asset_put16(pages[37].items[0].retained + 0xe0, 0);
                front->screen = 37;
            }
        } else if (front->scene_flags == (front->attract_shown ? 62 : 125) && !race_link_enabled) {
            front->scene_flags = 0;
            ++front->attract_phase;
            if (!front->attract_movie) {
                /* Retail's font_override and exit (one native flag), then
                 * the movie for the next attract. */
                if (front->attract_phase >= 5) front->quit = front->attract_movie = 1;
            } else {
                if (front->attract_phase == 5) frontend_attract_movie(game);
                if (front->attract_phase >= 34 || (front->attract_shown == 1 && front->attract_phase == 5)) {
                    front->attract_phase = 0;
                    front->attract_movie = 0;
                    front->attract_shown = 1;
                    front->screen = front->attract_return;
                    front->clock = ship_controller_clock(&game->poll, &game->frame);
                    front->idle_deadline = (int32_t)((uint32_t)front->clock + 10000u);
                    front->attract_deadline = (int32_t)((uint32_t)front->clock + 20000u);
                }
            }
        }
    }
}

void ship_game_frontend_present(ShipGame *game)
{
    ShipFrontendRuntime *front = &game->frontend;
    if (front->fade > 0) front->fade = front->fade > 341 ? front->fade - 341 : 0;
    if (front->skip_present) {
        front->skip_present = 0;
        if (ship_scene_on) ship_scene_discard();
    } else {
        if (front->name_flash) {
            /* 80100094 flashes white in average blending after a cheat. */
            const int16_t xy[4][2] = {{0, 0}, {512, 0}, {0, 256}, {512, 256}};
            ShipRenderer *renderer = &game->renderer;
            ship_renderer_link(renderer->ot, ship_effect_flat_quad(renderer, xy, (CVECTOR){255, 255, 255, 0}, 1));
            DR_MODE *mode = (void *)renderer->packets;
            renderer->packets += sizeof *mode;
            SetDrawMode(mode, 1, 1, GetTPage(0, 0, 0, 0), NULL);
            ship_renderer_link(renderer->ot, mode);
            ship_overlay_flat(xy, (CVECTOR){255, 255, 255, 0}, 0, true);
            front->name_flash = false;
        }
        ship_frame_draw(&game->presentation, -1);
        ship_frame_present(&game->presentation, &game->resources.loading);
    }
    front->card_flags = (int32_t)((uint32_t)front->card_flags + 1u);
}
