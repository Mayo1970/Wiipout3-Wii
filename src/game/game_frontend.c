/* Retail MainFeLoop 800dc0b0. Game-code notice: src/game/UPSTREAM_NOTICE. */
#include "game_main.h"
#include "cheats.h"
#include "game_state.h"
#include "asset.h"
#include "effects.h"
#include "resources.h"
#include "sound_reverb.h"
#include "save_order.h"
#include "nfe_save.h"
#include "progression.h"
#include "transform_ops.h"
#include "progression_awards.h"
#include "racer_state.h"
#include "card.h"
#include "pad_native.h"
#include "wipe/config.h"
#include <romio.h>
#include <libetc.h>
#include <stdio.h>
#include "ship_abort.h"
#include <string.h>

void ship_game_frontend_pages_refresh(ShipGame *game)
{
    ShipFrontendRuntime *front = &game->frontend;
    const ShipExecutableData *exe = &game->executable;
    const ShipFrontendPageText text = {
        .messages = (const char *const *)game->language.strings,
        .tracks = (const char (*)[64])ship_executable_at(exe, 0x801749f8, 8 * 64),
        .vehicles = (const char (*)[64])ship_executable_at(exe, 0x801751f8, 6 * 64),
        .teams = (const char (*)[64])ship_executable_at(exe, 0x80175378, 8 * 64),
        .profile = front->profile, .display_mode = (uint32_t)game->display_mode,
        .font_selection = ship_asset_u16(ship_executable_at(exe, 0x80175794, 2)),
        .font_value = *ship_executable_at(exe, 0x80175778, 1),
    };
    ship_frontend_pages_fill(front->pages, front->classes, front->medals, &text);
    if (link_player_menu(game->port_settings.values.input_devices)) {
        ShipFrontendMenuPage *split = &front->pages[SHIP_FRONTEND_SPLIT_MENU];
        ShipFrontendMenuItem *single = &split->items[SHIP_FRONTEND_SINGLE_ROW];
        *single = split->items[0];
        strcpy((char *)single->retained, text.messages[93]);
        ship_asset_put16(single->retained + 0xe0, SHIP_FRONTEND_SINGLE_MENU);
        ship_asset_put16(split->title + 0x42, SHIP_FRONTEND_SINGLE_ROW + 1);
    }
    if (game->port_settings.values.flags & LINK_SETTINGS_GAME_MENU) {
        ShipFrontendMenuPage *main = &front->pages[3];
        unsigned row = ship_asset_u16(main->title + 0x42);
        if (getenv("SHIP3OUT_RECORDINGS")) {
            const unsigned options = row - 1;
            main->items[row++] = main->items[options];
            main->items[options] = main->items[1];
            main->items[options].enabled = 1;
            strcpy((char *)main->items[options].retained, "PLAY RECORDING");
            ship_asset_put16(main->items[options].retained + 0xe0, LINK_SCREEN_RECORDINGS);
        }
        main->items[row] = main->items[1];
        main->items[row].enabled = 1;
        strcpy((char *)main->items[row].retained, "EXIT");
        ship_asset_put16(main->items[row].retained + 0xe0, SHIP_FRONTEND_EXIT);
        ship_asset_put16(main->title + 0x42, (uint16_t)(row + 1));
    }
}

void ship_game_frontend_begin(ShipGame *game)
{
    ShipFrontendRuntime *front = &game->frontend;
    ship_trial_close(&front->trial);
    /* 801179b8's archive feeds MainFeLoop's textures, icons and text. A
     * level load starts a fresh temp heap. The NFE code entry is linked, so
     * it is skipped. */
    ship_heap_reset(ship_temp_heap, NULL);
    ship_archive_open(&game->files, "\\WIPEOUT3\\NFE.PB;1");
    ship_archive_next();
    front->skip_present = 0;
    front->name_flash = false;
    front->card_flags = front->scene_flags = 0;
    racer_class_index = 0;
    race_split_screen = 0;
    const ShipRacerClass parameters = {
        racer_class_projection_width[0], racer_class_projection_scale_x[0], racer_class_camera_left[0],
        racer_class_camera_right[0], racer_class_projection_height[0], racer_class_projection_scale_y[0],
    };
    ship_racer_projection(&game->game_renderer, &parameters);
    menu_mode = 1;
    front->input_mode = 1;
    front->quit = front->choice = 0;
    front->quit_prompt = SHIP_QUIT_CLOSED;
    front->eliminator_repeat[0] = front->eliminator_repeat[1] = -10;
    front->menu_input = 1;
    front->clock = ship_controller_clock(&game->poll, &game->frame);
    front->idle_deadline = (int32_t)((uint32_t)front->clock + 20000u);
    front->attract_deadline = (int32_t)((uint32_t)front->idle_deadline + 20000u);
    ship_sound_reverb_depth(&game->sound.reverb, 0);
    ship_sound_scene_mute(&game->sound, &game->spatial, (ShipSoundPhase){0, 0});
    ship_view_position((ViewObject *)game->assets.root, 0, 0, 0);
    ship_transform_camera_rotation(game->assets.root, 0, 0, 0);
    ship_view_position((ViewObject *)game->assets.root->parent, 0, 0, 0);
    ship_transform_camera_rotation(game->assets.root->parent, 0, 0, 0);
    /* 80137df4 is empty in retail. */
    front->pages = ship_heap_alloc_rear(ship_temp_heap, SHIP_FRONTEND_PAGES * sizeof *front->pages);
    front->packets = ship_heap_alloc_rear(ship_temp_heap, 512 * sizeof *front->packets);
    if (!front->pages || !front->packets) abort();
    memset(front->packets, 0, 512 * sizeof *front->packets);
    sprintf(front->profile, "[%s]", game->language.strings[123]);
    ship_game_frontend_pages_refresh(game);
}

/* 800d4894: both ports into the menu copies (active-high buttons) and the
 * racers' pad records, with the one-sample disconnect grace.  While player
 * two chooses (8011767c(2)), port 1 alone drives player one's state: its
 * buttons word, its held bits and their new presses. */
static void frontend_sample_pads(ShipGame *game, bool immediate)
{
    ShipFrontendRuntime *front = &game->frontend;
    ship_controller_publish(&game->poll, &game->frame);
    while (ship_controller_take(&game->poll, &game->frame)) {}
    front->connected = 0;
    for (unsigned i = 0; i < 2; ++i) {
        uint8_t snapshot[8] = {0, 0, 0xff, 0xff, 0x80, 0x80, 0x80, 0x80};
        const uint8_t *pad = ship_controller_pad(&game->poll, (int32_t)i * 4);
        if (immediate) {
            ship_psyz_pad_snapshot(i, snapshot);
            pad = snapshot;
        }
        uint8_t record[10];
        ship_controller_record(record, pad);
        /* The record is pad bytes; the frontend struct holds host halfwords. */
        front->pads[i] = (ShipFrontendPad){ship_asset_u16(record), ship_asset_u16(record + 2), record[4],
                                           {record[5], record[6], record[7]}, {record[8], record[9]}};
        ship_controller_record(i ? race_secondary_racer->pad_sample : race_primary_racer->pad_sample, pad);
        if (front->pads[i].type == 0x2300 || front->pads[i].type == 0x4100 || front->pads[i].type == 0x7300) {
            front->disconnected[i] = 0;
            front->connected |= (uint16_t)(1u << i);
        } else if ((int16_t)++front->disconnected[i] < 2) front->connected |= (uint16_t)(1u << i);
        else front->disconnected[i] = 2;
        front->pads[i].buttons = (uint16_t)~front->pads[i].buttons;
    }
}

static void frontend_route_secondary(ShipGame *game, bool decoded)
{
    ShipFrontendRuntime *front = &game->frontend;
    if (!ship_frontend_return(2, front->screen, front->pages[13].selected, front->pages[12].selected)) return;
    Racer *primary = race_primary_racer, *secondary = race_secondary_racer;
    if (front->connected & 2) {
        memcpy(primary->pad_sample + 2, secondary->pad_sample + 2, 2);
        if (!decoded) {
            const uint16_t held = secondary->held_pad_buttons;
            secondary->held_pad_buttons = 0;
            secondary->previous_pad_buttons = held;
            ship_control_hold(secondary, &race_countdown_state);
            secondary->pressed_pad_buttons = secondary->held_pad_buttons & ~held;
        }
        primary->pressed_pad_buttons = secondary->pressed_pad_buttons;
        primary->held_pad_buttons = secondary->held_pad_buttons;
    } else {
        memset(primary->pad_sample + 2, 0, 2);
        primary->pressed_pad_buttons = 0;
        primary->held_pad_buttons = 0;
    }
}

void ship_game_frontend_assets(ShipGame *game)
{
    ShipFrontendRuntime *front = &game->frontend;
    ShipFrontendMenuPage *pages = front->pages;
    uint8_t player = (uint8_t)race_primary_racer_index;
    ship_frontend_card_import(&game->entry, front->card, &player, &event_script_flags, "Game");
    game->entry.saved_music_selection = game->entry.music_selection;

    front->texture_base = game->textures.count;
    ship_active_heap = ship_temp_heap;
    for (unsigned i = 0; i < 2; ++i) {
        ship_texture_unpack(&game->texture_batch, ship_archive_entry(0));
        ship_texture_publish(&game->textures, &game->texture_batch);
        ship_archive_next();
    }
    ship_active_heap = ship_main_heap;
    texture_slot_count = (uint16_t)game->textures.count;
    memcpy(front->textures, game->texture_table + front->texture_base, sizeof front->textures);
    ship_frame_color(&game->frame, 107, 99, 90);
    front->replay_names[0][0] = front->replay_names[1][0] = 0;
    front->replay_state = 0;
    for (unsigned i = 0; i < 15; ++i) race_racers[i].local_view_slot = 0;
    if (front->attract_shown == 1 || front->attract_phase) front->screen = 0;
    if (front->race_mode == 2) {
        bool refresh = false;
        switch (front->menu_counter) {
        case 6:
            refresh = true; front->screen = 3; pages[3].selected = 3;
            break;
        case 7:
            refresh = true; front->screen = 3;
            break;
        case 8:
            refresh = true; front->screen = 3; pages[3].selected = 2;
            if (front->result_class < 4) {
                static const int16_t selections[4] = {0, 2, 1, 3};
                pages[8].selected = selections[front->result_class];
            }
            break;
        default:
            if ((uint32_t)front->screen >= 2) front->screen = 3;
            break;
        }
        if (refresh) {
            const ShipFrontendSelection selection = {
                .screen = pages[3].selected, .option = pages[39].selected, .link_option = pages[40].selected,
                .speed = pages[43].selected, .track = pages[5].selected, .challenge_track = pages[32].selected,
                .link_status = race_link_mode,
            };
            int32_t mode = ship_frontend_mode(&selection);
            ship_frontend_challenge_page(pages, ship_cheats_profile(game), front->screen, mode);
            ship_frontend_class_page(pages, ship_cheats_profile(game), front->screen, mode, race_link_mode);
            pages[9].selected = 0;
            while (pages[9].selected + 1 < 8 && pages[9].items[pages[9].selected + 1].enabled) ++pages[9].selected;
            pages[4].selected = 0;
            while (pages[4].selected + 1 < 4 && pages[4].items[pages[4].selected + 1].enabled) ++pages[4].selected;
        }
    } else if (front->race_mode == 0 || front->race_mode == 1) {
        race_link_mode = (uint8_t)front->race_mode;
        front->screen = front->race_mode ? 41 : 40;
        front->link_selection = 7;
        pages[3].selected = front->link_mode ? 6 : 7;
    } else front->screen = 0;
    frontend_sample_pads(game, false);
    frontend_route_secondary(game, false);
    pages[3].items[6].enabled = (front->connected & 3) == 3;
    front->dialog = 0;
    /* 800c0430: both card icons into temp-owned records and VRAM; the second
     * replaces the first. */
    ship_active_heap = ship_temp_heap;
    for (unsigned i = 0; i < 2; ++i) {
        front->icon = ship_texture_upload_indexed(ship_archive_entry(0), 1);
        ship_archive_next();
    }
    ship_active_heap = ship_main_heap;
    /* 800e0260: the lines point into the archive-owned text, which lives
     * until the race's archive replaces NFE.PB. */
    front->line_count = ship_frontend_text_lines(front->lines, sizeof front->lines / sizeof *front->lines,
                                                 ship_archive_entry(0), ship_archive_entry_size());
    ship_archive_next();
    front->input_active = 0;
    strcpy((char *)pages[22].title + 0x24, (const char *)game->language.strings[87]);
    if (front->result_pending) {
        front->result_pending = 0;
        pages[3].selected = 1;
        front->screen = 33;
    }
    ship_frontend_controls_pack(front->card, &game->controls);
    memcpy(front->controls, front->card + 0x34, sizeof front->controls);
}

void ship_game_frontend_finish(ShipGame *game)
{
    ShipFrontendRuntime *front = &game->frontend;
    ShipFrontendMenuPage *pages = front->pages;
    ship_controller_calibrate(&game->poll, 0, 0, 6, 80, 0, 255);
    ship_controller_calibrate(&game->poll, 4, 0, 6, 80, 0, 255);
    if (race_phase == 6) game->entry.track_id = 1;
    front->presentation_mode = 2;
    front->attract_phase = 0;
    ship_control_latch(race_racers, race_racer_count);
    ship_loading_finish_pair(&game->loading);
    ship_resources_finish(ship_game_resources(game));
    ship_display_dither(&game->display, 0);
    ship_frame_color(&game->frame, 107, 99, 90);
    game->sound_mode = game->entry.mono_audio ? 1 : 2;
    ship_sound_engine_stop(&game->sound, &game->spatial, &game->sound_engine, 107);
    ship_sound_output_mode(&game->sound, game->sound_mode, (ShipSoundExternal){0});
    ship_sound_engine_start(&game->sound, &game->spatial, &game->sound_geometry, &game->sound_engine);
    ship_sound_cd_volume(&game->sound, game->entry.music_volume * 255 / 100);
    ship_sound_master_volume(&game->sound, game->entry.sfx_volume, game->entry.sfx_volume);
    ship_heap_report(ship_main_heap, "About to MainFeLoop");
    ship_heap_report(ship_temp_heap, "About to MainFeLoop");
    /* Ship3out does not prompt for a physical card on the first visit to
     * the frontend; with card_auto they load its save here. */
    if (front->loaded) {
        front->loaded = 0;
        front->cards.flags[0] = 1;
        ship_frontend_card_poll(&front->cards, &game->frame, 0, front->card_flags);
        if (front->card_auto) ship_game_autoload(game);
    }
    pages[43].selected = game->entry.track_group == 0;
    pages[4].selected = (int8_t)game->entry.speed_class;
    if (game->entry.track_group == 2) {
        pages[3].selected = 5;
        pages[40].selected = 3;
    }
    if (front->link_mode) {
        pages[3].selected = 6;
        pages[39].selected = 0;
        if (front->menu_counter == 7) pages[40].selected = pages[39].selected = 1;
        else if (front->menu_counter == 6) pages[40].selected = pages[39].selected = 2;
        if (game->entry.track_group == 2) pages[39].selected = 3;
        if (front->screen == SHIP_FRONTEND_SINGLE_MENU &&
            link_player_menu(game->port_settings.values.input_devices))
            front->screen = SHIP_FRONTEND_SPLIT_MENU;
    }
    if (game->entry.track_group == 2) {
        int32_t status;
        pages[32].selected = (int16_t)ship_challenge_class(game->entry.track_id - 1, &status);
    }
}

/* 800d4ae8: expose only the negotiated device's controller pages. */
static void frontend_device_pages(ShipGame *game)
{
    ShipFrontendRuntime *front = &game->frontend;
    ShipFrontendMenuPage *pages = front->pages;
    ship_asset_put16(pages[14].title + 0x42, 10);
    pages[13].items[2].enabled = ship_controller_actuators(&game->controller, 0) ||
                                  ship_controller_actuators(&game->controller, 4);
    for (unsigned port = 0; port < 2; ++port) {
        const uint16_t type = front->pads[port].type;
        if (type == 0x4100 || type == 0x7300 || type == 0x2300) {
            const bool buttons = type != 0x2300;
            ship_asset_put16(pages[13].items[port].retained + 0xe0, buttons ? 14 : 21);
            if (front->screen == 14 && pages[13].selected == (int16_t)port) {
                ship_asset_put16(pages[14].items[9].retained + 0xe0, buttons ? 13 : 21);
                pages[14].items[2].enabled = pages[14].items[7].enabled = buttons;
            }
        } else if (ship_frontend_return(port + 1, front->screen, pages[13].selected, pages[12].selected)) {
            ship_asset_put16(pages[14].title + 0x42, 0);
        }
    }
}

/* 800dbd88: roster-owned player names override the persistent credits rows. */
static void frontend_names(ShipGame *game)
{
    RosterEntry *entry = &game->entry;
    ShipFrontendRuntime *front = &game->frontend;
    const char *first = entry->local_p1_name, *second = entry->local_p2_name;
    if (race_link_mode == 0) {
        if (strncmp(entry->remote_p1_name, "PLAYER ", 7) == 0)
            strcpy(entry->remote_p1_name, front->pages[3].selected == 6 ? "PLAYER 3" : "PLAYER 2");
        if (strncmp(entry->remote_p2_name, "PLAYER ", 7) == 0)
            strcpy(entry->remote_p2_name, front->pages[3].selected == 6 ? "PLAYER 4" : "PLAYER 3");
    } else if (race_link_mode == 1) {
        /* Link display aliases must not overwrite saved local defaults. */
        if (strcmp(first, "PLAYER 1") == 0) first = front->movie_state ? "PLAYER 3" : "PLAYER 2";
        if (strcmp(second, "PLAYER 2") == 0) second = front->movie_state ? "PLAYER 4" : "PLAYER 3";
    }
    strcpy(front->player_names[8], "A WALKER");
    strcpy(front->player_names[9], "G MCKILL");
    strcpy(front->player_names[10], "JOSEE");
    strcpy(front->player_names[11], "BEN");
    strcpy(front->player_names[race_primary_racer_index], first);
    if (race_secondary_racer_index >= 0) strcpy(front->player_names[race_secondary_racer_index], second);
    if (race_remote_primary_index >= 0) strcpy(front->player_names[race_remote_primary_index], entry->remote_p1_name);
    if (race_remote_secondary_index >= 0) strcpy(front->player_names[race_remote_secondary_index], entry->remote_p2_name);
}

void ship_game_frontend_poll(ShipGame *game)
{
    ShipFrontendRuntime *front = &game->frontend;
    ShipFrontendMenuPage *pages = front->pages;
    const ShipExecutableData *exe = &game->executable;
    ship_frame_claim(&game->frame);
    ship_game_music_update(game);
    front->clock = ship_controller_clock(&game->poll, &game->frame);
    front->input_active = 0;
    for (unsigned i = 0; i < 512; ++i) front->packets[i].active = 0;
    const bool fast = (game->port_settings.values.flags & LINK_SETTINGS_FAST_MENU) != 0;
    race_primary_racer_index = race_link_mode == 2 || !race_link_enabled || race_link_mode == 0 ? 9 : 8;
    race_primary_racer = &race_racers[race_primary_racer_index];
    race_secondary_racer = &race_racers[10];
    if (fast) frontend_sample_pads(game, true);
    ship_control_latch(race_racers, race_racer_count);
    ship_control_hold(race_primary_racer, &race_countdown_state);
    ship_control_hold(race_secondary_racer, &race_countdown_state);
    /* NFE's 8011ac04 calls pass cleared scalar masks, not the racer's
     * ControlState address (lw a2 at 800dcc90/800dcce8). They do not update
     * these racers. Menu input uses the held-button state populated above. */
    ship_racer_input_edges(race_racers, race_racer_count, &front->input_pending, &front->input_latched);
    if (!fast) frontend_sample_pads(game, false);
    frontend_route_secondary(game, fast);
    frontend_device_pages(game);
    /* Native local play has no PSX serial-link transport. */
    if (race_link_enabled != 0) abort();
    frontend_names(game);
    const ShipFrontendSelection selection = {
        .screen = pages[3].selected, .option = pages[39].selected,
        .link_option = pages[40].selected, .speed = pages[43].selected,
        .track = pages[5].selected, .challenge_track = pages[32].selected,
        .link_status = race_link_mode,
    };
    const int32_t mode = ship_frontend_mode(&selection);
    if (front->screen == 43) {
        const uint16_t next = pages[3].selected == 2 ? 8 : 4;
        ship_asset_put16(pages[43].items[0].retained + 0xe0, next);
        ship_asset_put16(pages[43].items[1].retained + 0xe0, next);
        const uint8_t *tracks = ship_executable_at(exe, 0x8017be44, 4);
        pages[5].selected = tracks[mode];
        pages[6].selected = tracks[3];
    }
    if (race_link_mode == 2) {
        const ShipProgressionAwards awards = {
            .profile = &player_profile, .entry = &frontend_code_state, .notes = &front->notes,
            .messages = (const uint8_t *const *)game->language.strings,
            .class_ranges = ship_executable_at(exe, 0x80175ca0, 9),
            .special_reward = &front->special_reward,
            .class_rewards = ship_executable_at(exe, 0x80175eec, 2), .mode = race_phase,
        };
        ship_progression_awards(&awards);
        ship_frontend_record_pages(pages, &player_profile, mode);
        pages[3].items[2].enabled = 1;
        ship_frontend_challenge_page(pages, ship_cheats_profile(game), front->screen, mode);
        pages[40].items[2].enabled = pages[39].items[2].enabled = pages[3].items[3].enabled = 1;
    }
    ship_frontend_class_availability(pages, ship_cheats_profile(game), mode);
    ship_frontend_class_page(pages, ship_cheats_profile(game), front->screen, mode, race_link_mode);
    bool unlocked = ship_frontend_unlock_refresh(&player_profile, (uint8_t *)&race_cheat_flags,
                                                       pages, &race_link_mode) ||
                            ((const uint8_t *)&race_cheat_flags)[4] != 0;
    /* The refresh reads and completes the earned profile, so the cheats' view goes over its pages. */
    const PlayerProfile *offered = ship_cheats_profile(game);
    if (offered != &player_profile) {
        ship_frontend_record_pages(pages, offered, mode);
        for (unsigned i = 0; i < 6; ++i) unlocked = unlocked || pages[32].items[i].enabled;
    }
    pages[40].items[3].enabled = pages[39].items[3].enabled = pages[3].items[5].enabled = unlocked;
    if (race_link_mode < 2) {
        const uint8_t *profile = (const uint8_t *)offered;
        for (unsigned track = 0; track < 8; ++track) {
            bool available = false;
            for (unsigned player = 0; player < 2 && !available; ++player) {
                for (unsigned speed = 0; speed < 4; ++speed) {
                    if (profile[0x1e58 + track + player * 8 + speed * 40] == 1) {
                        available = true;
                        break;
                    }
                }
            }
            pages[6].items[track].enabled = pages[7].items[track].enabled = available;
        }
    }
}

void ship_game_frontend_end(ShipGame *game)
{
    ShipFrontendRuntime *front = &game->frontend;
    /* Retail's exit local: only the attract demo leaves with a phase. */
    const bool attract = front->attract_phase != 0;
    if (!front->quit) {
        fprintf(stderr, "[G] frontend: exit without a race selection\n");
        abort();
    }
    game->frontend_result = attract;
    front->menu_input = 0;
    front->menu_counter = race_phase;
    front->race_mode = race_link_mode;
    front->link_mode = race_split_screen;
    ship_frame_color(&game->frame, 0, 0, 0);
    game->loading.label = (const uint8_t *)game->language.strings[168];
    game->loading.link_mode = race_split_screen;
    game->loading.font_override = front->quit;
    ship_resources_begin(ship_game_resources(game), &game->display, ship_loading_screen);
    const RosterEntry *entry = &game->entry;
    ship_controller_calibrate(&game->poll, 0, (int8_t)entry->p1_twist_center_offset, entry->p1_twist_dead_zone, entry->p1_twist_endpoint, 0, 255);
    ship_controller_calibrate(&game->poll, 4, entry->p2_twist_center_offset, entry->p2_twist_dead_zone, entry->p2_twist_endpoint, 0, 255);
    ship_active_heap = ship_temp_heap;
    for (int32_t i = front->texture_base; i < (int32_t)texture_slot_count; ++i)
        ship_heap_free(ship_active_heap, (uintptr_t)game->texture_table[i]);
    game->resources.phase = 0;
    ship_active_heap = ship_main_heap;
    DrawSync(0);
    front->input_mode = 0;
    if (attract) {
        /* MainFeLoop's attract tail: a random class picks the demo course
         * (80104aa0, 80117c08, 80117cf4) for an unlinked mode-0 race. */
        RosterEntry *setup = &game->entry;
        setup->entrant_count = setup->configured_grid_size;
        const int32_t pick = ship_effect_random(&cosmetic_random) % 2;
        const uint8_t course = front->attract_course;
        setup->speed_class = 1;
        setup->track_id = (uint8_t)(ship_challenge_track(course, pick) + 1);
        setup->ship_class_pool[0] = (uint8_t)ship_challenge_track_order(course);
        setup->ship_class_pool[3] = 3;
        setup->ship_class_pool[1] = 1;
        setup->ship_class_pool[2] = 2;
        race_phase = 0;
        race_split_screen = 0;
        race_secondary_racer_index = -1;
        /* The next course advances only while its class-1 row unlock is set.
         * At course 7 retail reads past its eight-entry stack copy, then
         * wraps to 0 whatever it read; that read is skipped. */
        if (course + 1 >= 8 || !player_profile.unlocks.rows[1].tracks[ship_challenge_track(course + 1, pick)])
            front->attract_course = 0;
        else
            front->attract_course = course + 1;
        race_roster_ready = 0;
        return;
    }
    /* 80137df4 is empty; VSync, not a host sleep, owns these five fields. */
    for (unsigned i = 0; i < 5; ++i) VSync(0);
}

/* Retail transfers a 0x100-byte header and 0x3000-byte payload in a two-block
 * card file. The payload after +0x232e and the rest of block two are not state. */
enum { SAVE_HEADER = 0x100, SAVE_TRANSFER_BYTES = SAVE_HEADER + 0x3000,
       SAVE_BYTES = CARD_GAME_BYTES, SAVE_PROFILE = 0x24, PROFILE_BYTES = 0x2270, SAVE_CONTROLS = 0x2294 };
static const char game_save[] = "bu00:" CARD_GAME_FILE;
_Static_assert(offsetof(PlayerProfile, best[2]) == PROFILE_BYTES, "retail profile payload");

bool ship_game_save_exists(void)
{
    int fd = psyz_open(game_save, FREAD);
    return fd >= 0 && psyz_close(fd) >= 0;
}

static void copy_saved_name(void *to, const void *from)
{
    const uint8_t *name = from;
    const uint8_t *end = memchr(name, 0, 8);
    const size_t length = end ? (size_t)(end - name) : 8;
    memcpy(to, name, length);
    ((uint8_t *)to)[length] = 0;
}

static void merge_progress_bytes(void *destination, const void *source, size_t size)
{
    uint8_t *to = destination;
    const uint8_t *from = source;
    for (size_t i = 0; i < size; ++i)
        if (from[i] > to[i]) to[i] = from[i];
}

static void merge_profile(const uint8_t source[PROFILE_BYTES])
{
    PlayerProfile saved;
    memcpy(&saved, source, PROFILE_BYTES);
    ship_save_order_profile(&saved);
    PlayerProfile *dst = &player_profile;
    for (unsigned mode = 0; mode < 2; ++mode)
        for (unsigned track = 0; track < 22; ++track)
            for (unsigned kind = 0; kind < 2; ++kind)
                for (unsigned rank = 0; rank < 4; ++rank) {
                    RecordEntry *to = &dst->records[mode][track][kind][rank];
                    const RecordEntry *from = &saved.records[mode][track][kind][rank];
                    if (from->time < to->time) {
                        to->time = from->time;
                        to->ship_class = from->ship_class;
                        copy_saved_name(to->name, from->name);
                    }
                }
    merge_progress_bytes(dst->race_awards, saved.race_awards, sizeof dst->race_awards);
    /* 800c11ac compares row pointers for the first two mode flags. The card
     * reader allocates below the live profile, so it never imports those flags. */
    const size_t tracks = offsetof(UnlockRow, tracks);
    for (unsigned row = 0; row < 4; ++row) {
        merge_progress_bytes(dst->unlocks.slots[row] + tracks, saved.unlocks.slots[row] + tracks,
                             sizeof(UnlockRow) - tracks);
    }
    const size_t results = offsetof(PlayerProfile, challenge_results);
    merge_progress_bytes((uint8_t *)dst + results, source + results, offsetof(PlayerProfile, best) - results);
    for (unsigned mode = 0; mode < 2; ++mode)
        for (unsigned cup = 0; cup < 4; ++cup) {
            BestRound *to = &dst->best[mode][cup];
            const BestRound *from = &saved.best[mode][cup];
            if (from->points > to->points ||
                (from->points == to->points && from->points == (cup == 3 ? 80 : 40) &&
                 from->time < to->time)) {
                copy_saved_name(to->name, from->name);
                memcpy(to->rounds, from->rounds, sizeof to->rounds);
                to->points = from->points;
                to->time = from->time;
            }
        }
}

/* Digital action order in the save. */
static const uint8_t save_actions[] = {5, 1, 0, 2, 4, 3, 6, 7};

/* Shared progress; automatic saves keep the card's retail settings while
 * ship3out.cfg owns the PC and console settings. */
static void save_progress(const ShipGame *game, uint8_t *data)
{
    memcpy(data + 18, game->entry.local_p1_name, 9);
    memcpy(data + 27, game->entry.local_p2_name, 9);
    memcpy(data + SAVE_PROFILE, &player_profile, PROFILE_BYTES);
    ship_save_order_profile(data + SAVE_PROFILE);
    data[0x232c] = race_cheat_flags.unlock_cheats[0];
    memcpy(data + 0x232d, ship_executable_at(&game->executable, 0x80175eec, 2), 2);
}

static void load_progress(ShipGame *game, const uint8_t *data)
{
    RosterEntry *entry = &game->entry;
    memcpy(entry->local_p1_name, data + 18, 9);
    memcpy(entry->local_p2_name, data + 27, 9);
    entry->local_p1_name[8] = entry->local_p2_name[8] = 0;
    ship_challenge_encode(&frontend_code_state, (const uint8_t *)entry->local_p1_name, (uint8_t *)&frontend_code_state + 0x12);
    ship_challenge_encode(&frontend_code_state, (const uint8_t *)entry->local_p2_name, (uint8_t *)&frontend_code_state + 0x1b);
    merge_profile(data + SAVE_PROFILE);
    race_cheat_flags.unlock_cheats[0] = data[0x232c];
    memcpy(ship_executable_at(&game->executable, 0x80175eec, 2), data + 0x232d, 2);
}

/* The payload after the header; `card` is MainFeLoop's card record with the
 * controls packed. Bytes it does not name stay as the caller zeroed them. */
static void save_payload(const ShipGame *game, const uint8_t *card, uint8_t *data)
{
    const RosterEntry *entry = &game->entry;
    ship_asset_put16(data, entry->music_volume);
    ship_asset_put16(data + 2, entry->sfx_volume);
    ship_asset_put16(data + 4, entry->display_offset_x);
    ship_asset_put16(data + 6, entry->display_offset_y);
    data[0x08] = entry->music_selection;
    data[0x09] = entry->mono_audio;
    data[0x0a] = entry->weapons_enabled;
    data[0x0b] = entry->camera_preset;
    data[0x0c] = entry->split_vertical;
    data[0x0d] = entry->widescreen;
    data[0x0e] = entry->configured_grid_size;
    data[0x0f] = entry->checkpoints_enabled;
    data[0x10] = entry->p1_rumble_enabled;
    data[0x11] = entry->p2_rumble_enabled;
    save_progress(game, data);
    memcpy(data + SAVE_CONTROLS, card + 0x34, sizeof game->frontend.controls);
    data[0x2326] = entry->p1_twist_center_offset;
    data[0x2327] = entry->p1_twist_dead_zone;
    data[0x2328] = entry->p1_twist_endpoint;
    data[0x2329] = (uint8_t)entry->p2_twist_center_offset;
    data[0x232a] = entry->p2_twist_dead_zone;
    data[0x232b] = entry->p2_twist_endpoint;
}

static ShipSaveStatus load_image(ShipGame *game, const uint8_t image[SAVE_BYTES])
{
    const uint8_t *data = image + SAVE_HEADER;
    if (image[0] != 'S' || image[1] != 'C' || image[3] != 2 ||
        ship_asset_u16(data) > 100 || ship_asset_u16(data + 2) > 255) return SHIP_SAVE_ERROR;
    RosterEntry *entry = &game->entry;
    ShipFrontendRuntime *front = &game->frontend;
    entry->music_volume = ship_asset_u16(data);
    entry->sfx_volume = ship_asset_u16(data + 2);
    entry->display_offset_x = ship_asset_u16(data + 4);
    entry->display_offset_y = ship_asset_u16(data + 6);
    entry->music_selection = data[0x08];
    entry->mono_audio = data[0x09];
    entry->weapons_enabled = data[0x0a];
    entry->camera_preset = data[0x0b];
    entry->split_vertical = data[0x0c];
    entry->widescreen = data[0x0d];
    entry->configured_grid_size = data[0x0e];
    entry->checkpoints_enabled = data[0x0f];
    entry->p1_rumble_enabled = data[0x10];
    entry->p2_rumble_enabled = data[0x11];
    entry->saved_music_selection = entry->music_selection;
    game->music_extended = 0;
    entry->p1_twist_center_offset = data[0x2326];
    entry->p1_twist_dead_zone = data[0x2327];
    entry->p1_twist_endpoint = data[0x2328];
    entry->p2_twist_center_offset = (int8_t)data[0x2329];
    entry->p2_twist_dead_zone = data[0x232a];
    entry->p2_twist_endpoint = data[0x232b];
    load_progress(game, data);
    for (unsigned p = 0; p < 2; ++p)
        for (unsigned mode = 0; mode < 3; ++mode) {
            const uint8_t *row = data + SAVE_CONTROLS + p * 54 + (mode == 1 ? 18 : 0);
            memcpy(front->controls + p * 54 + mode * 18, row, 18);
            for (unsigned i = 0; i < sizeof save_actions; ++i)
                game->controls.action[save_actions[i]][p][mode] = ship_asset_u16(row + 2 * i);
        }
    memcpy(front->card + 0x34, front->controls, sizeof front->controls);
    front->presentation_mode = 2;
    game->sound_mode = entry->mono_audio ? 1 : 2;
    ship_sound_output_mode(&game->sound, game->sound_mode, (ShipSoundExternal){0});
    ship_sound_cd_volume(&game->sound, (uint8_t)(entry->music_volume * 255 / 100));
    ship_sound_master_volume(&game->sound, entry->sfx_volume, entry->sfx_volume);
    return SHIP_SAVE_LOADED;
}

/* Screen 20's Load and Save, which only older recordings reach. */
ShipSaveStatus ship_game_save(ShipGame *game, bool write)
{
    if (!ship_psyz_card_present(0)) return SHIP_SAVE_ERROR;
    uint8_t image[SAVE_BYTES];
    ShipFrontendRuntime *front = &game->frontend;
    if (write) {
        memset(image, 0, sizeof image);
        ship_frontend_save_header(image, "Game", front->icon, false);
        ship_frontend_controls_pack(front->card, &game->controls);
        save_payload(game, front->card, image + SAVE_HEADER);
        return ship_psyz_card_replace(game_save, image, sizeof image) ? SHIP_SAVE_WRITTEN : SHIP_SAVE_ERROR;
    }
    const int fd = psyz_open(game_save, FREAD);
    if (fd < 0) return SHIP_SAVE_MISSING;
    const long bytes = psyz_read(fd, image, sizeof image);
    psyz_close(fd);
    return bytes >= SAVE_TRANSFER_BYTES ? load_image(game, image) : SHIP_SAVE_ERROR;
}

/* The card save as last loaded or written. Its settings stay as they were
 * on the card, or as retail defaults in a new save: ship3out.cfg keeps
 * ship3out's. `ready` once the front end has loaded the save or, without
 * one, made the header a new save gets. */
static struct {
    uint8_t image[SAVE_BYTES];
    bool ready;
} autosave;

void ship_game_card_defaults(const ShipGame *game)
{
    uint8_t card[sizeof game->frontend.card] = {0};
    ship_frontend_controls_pack(card, &game->controls);
    memset(autosave.image, 0, sizeof autosave.image);
    save_payload(game, card, autosave.image + SAVE_HEADER);
}

void ship_game_autoload(ShipGame *game)
{
    if (!ship_psyz_card_present(0)) return;
    const int fd = psyz_open(game_save, FREAD);
    if (fd >= 0) {
        uint8_t image[SAVE_BYTES];
        const long bytes = psyz_read(fd, image, sizeof image);
        psyz_close(fd);
        if (bytes < SAVE_TRANSFER_BYTES || image[0] != 'S' || image[1] != 'C' || image[3] != 2) {
            fprintf(stderr, "[G] the card's game save is unreadable; it is kept and not saved over\n");
            return;
        }
        memset(image + bytes, 0, sizeof image - bytes);
        memcpy(autosave.image, image, sizeof image);
        load_progress(game, image + SAVE_HEADER);
    } else {
        ship_frontend_save_header(autosave.image, "Game", game->frontend.icon, false);
    }
    /* What a save would write now: only later changes reach the card. */
    save_progress(game, autosave.image + SAVE_HEADER);
    autosave.ready = true;
}

bool ship_game_autosave(const ShipGame *game)
{
    if (!autosave.ready) return true;
    uint8_t image[SAVE_BYTES];
    memcpy(image, autosave.image, sizeof image);
    save_progress(game, image + SAVE_HEADER);
    if (!memcmp(image, autosave.image, sizeof image)) return true;
    memcpy(autosave.image, image, sizeof image);
    return ship_psyz_card_replace(game_save, autosave.image, sizeof autosave.image);
}
