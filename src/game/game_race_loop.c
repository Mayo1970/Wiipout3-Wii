/* Native 8012268c race loop, recovered from ag3-decomp src/fun_8012268c.c.
 * Game-code notice: src/game/UPSTREAM_NOTICE. */
#include "game_main.h"
#include "game_state.h"
#include "camera_player.h"
#include "camera_update.h"
#include "camera_projection.h"
#include "control_frame.h"
#include "collision_vectors.h"
#include "gte_native.h"
#include "scene_overlay.h"
#include "pad_native.h"
#include "event_lifecycle.h"
#include "heap.h"
#include "player_control.h"
#include "ai_control.h"
#include "race_restart.h"
#include "race_rules.h"
#include "racer_feedback.h"
#include "racer_effects.h"
#include "racer_state.h"
#include "recording_restart.h"
#include "rescue_droid.h"
#include "hud_widgets.h"
#include "pause_menu.h"
#include "resident_basics.h"
#include "start_control.h"
#include "screen_overlay.h"
#include "racer_runtime.h"
#include "resource_runtime.h"
#include "sound_reverb.h"
#include "scene_record.h"
#include <libgte.h>
#include <stdio.h>
#include "ship_abort.h"
#include <string.h>

static bool race_countdown_running(void)
{
    return race_countdown_state.halt == 0 || race_countdown_state.run_on != 0;
}

void ship_game_race_restart(ShipGame *game, int32_t mode)
{
    ShipGameRace *race = &game->race;
    ShipRaceReplay *replay = &race->replay;
    replay->cursor = 0;
    if (race->playback_mode != 2) {
        replay->count = 0;
        replay->sample_count = 0;
        const uint32_t flags = game->port_settings.values.flags;
        replay->detached = false;
        replay->capture = !game->frontend_result && ((flags &
            (LINK_SETTINGS_FAST_MENU | LINK_SETTINGS_PRESENTATION | LINK_SETTINGS_GAME_MENU)) ||
            (race_phase == 1 && getenv("SHIP3OUT_TRIALS")));
#ifdef __wii__
        replay->capture &= race_phase == 1;
#endif
        memset(race->airbrakes, 0, sizeof race->airbrakes);
    }
    memset(race->next_hyperthrust, 0, sizeof race->next_hyperthrust);
    memset(race->step_sections, 0, sizeof race->step_sections);
    memset(&race->contacts, 0, sizeof race->contacts);
    memset(race->wall_impacts, 0, sizeof race->wall_impacts);
    memset(race->track_motion, 0, sizeof race->track_motion);
    memset(race->ai_motion, 0, sizeof race->ai_motion);
    race->crossings_pending = 0;
    race->music_banner = 0;
    game->sound_engine.reverb_gate = 0; /* 80176270 */
    race->timing.poll = &game->poll;
    race->timing.frame = &game->frame;
    ShipRaceRestart restart = {
        .field = &race->grid, .runtime = &game->racers, .timing = &race->timing,
        .countdown = &race_countdown_state, .setting = &game->entry.race_menu_state,
        .challenge = &game->challenge, .scores = game->challenge_scores, .tallies = game->challenge_tallies,
        .sound = &game->sound, .spatial = &game->spatial, .geometry = &game->sound_geometry,
        .engine = &game->sound_engine, .stop_mask = 0, .output_mode = game->sound_mode, .external = {0},
        .circuit = &race->circuit.circuit, .weapons = game->assets.weapons, .entries = game->assets.entries,
        .four_reserved = &race->four_reserved, .targeted = race->targeted, .type8 = &race->type8,
        .main_camera = &race->camera, .active_camera = &race->active_camera,
        .random_b = &race->frame_clock, .unknown_d75c0 = &race->unknown_d75c0,
        .ready = race->wrecks, .energy_fraction = race->energy_fraction,
        .previous_energy = race->previous_energy, .energy = race->energy,
        .unknown_8f0ac = &race->unknown_8f0ac, .menu_page = &race->menu_page,
        .dim_value = &race->dim_value, .fade_step = &race->fade_step,
        .fade_value = &race->fade_value, .menu_state = &race->menu_state,
        .replay_override = &race->replay_override, .exit_pending = &race->exit_pending,
        .attract_idle_ticks = &race->attract_idle_ticks, .birds = &race->birds, .link_mode = race_split_screen,
        .particles = &race->particles,
    };
    ship_race_restart(&restart);
    race->full_effects = NULL;
    ship_animations_restore(&race->animations, &game->spatial, &game->sound_geometry, race->events.sources,
                            race->events.source_count, game->entry.track_id);
    ship_droid_animation_reset(&game->droid);
    /* 80112ac4 is empty. */
    if (race->playback_mode == 1) {
        race->recording.seed_a = game->random_master;
        race->recording.seed_b = (uint32_t)game->random_pickup;
        race->recording.viewed = race_primary_racer_index;
        race->recording.phase = race_phase;
        ship_recording_begin_local(&race->recording, mode);
    }
    if (race->playback_mode == 2 || race_phase == 1) {
        ShipRecordingRestart recording = {
            .grid = &race->grid, .racers = race_racers, .classes = race->classes,
            .entrants = racer_ship_by_slot, .seed = game->random_master,
            .random = (uint32_t)game->random_pickup, .query_seed = (uint32_t)game->random_query,
            .selected = race_replay_target_index, .reset = race->recording_pending, .racer_count = race_racer_count,
            .start_handler = (void (*)())(void (*)(void))ship_start_control,
            .camera_handler = (void (*)())(void (*)(void))ship_camera_update,
        };
        ship_recording_restart(&recording);
        game->random_master = recording.seed;
        game->random_pickup = (int32_t)recording.random;
        game->random_query = (int32_t)recording.query_seed;
        race->recording_pending = recording.reset;
    }
    for (int32_t i = 0; i < race->section_marker_count; ++i) {
        race->section_markers[i].timer = 0;
        race->section_markers[i].value = 0;
    }
    ship_challenge_start(&(ShipChallengeStart){
        .racers = race_racers, .circuit = &race->circuit.circuit, .start = race->start,
        .bonuses = (const FaceSlot (*)[6])race->bonuses, .origin_route = race->circuit.origin_route,
        .phase = race_phase, .challenge_class = game->entry.speed_class,
        .entrants = game->entry.entrant_count, .track = game->entry.track_id,
    });
    /* Retail first clears the mode when 8018ae34 byte 11 is set; both paths end at 2.
     * Here COLLIDE gets a mode of its own. */
    race->collision_mode = race_cheat_flags.collision_cheat ? SHIP_WALL_REBOUND : 2;
    if (race_link_enabled != 0 && race_phase != 6) {
        fprintf(stderr, "[G] unported challenge race setup: 80117bb8\n");
        abort();
    }
    ship_heap_report(ship_main_heap, "About to Start Race");
    ship_heap_report(ship_temp_heap, "About to Start Race");
}

static int32_t race_feedback_enabled(const ShipGame *game, int32_t index, uint8_t setting)
{
    return game->race.playback_mode == 2 || !(race_ships[index].flags & 0x40) ? 0 : setting;
}

/* 8012bffc: finish queued drawing before releasing the live race owners. */
void ship_game_race_exit(ShipGame *game, bool reset_session)
{
    ship_frame_reset(&game->frame);
    ship_frame_mask(&game->frame, 0);
    ship_frame_resize(&game->frame, ship_temp_heap, 2);
    ship_resources_begin(ship_game_resources(game), &game->display, ship_loading_screen);
    if (race_phase != 6) race_phase = 99;
    if (race_link_enabled && reset_session) ship_game_session_reset();
    game->racers.race_mode = race_phase;
    game->racers.participant_mode = race_link_mode;
    ship_racers_reset(&game->racers);
    race_primary_racer = game->racers.selected;
    race_secondary_racer = game->racers.extra;
    race_active_racer = game->racers.active;
    ship_sound_scene_mute(&game->sound, &game->spatial, (ShipSoundPhase){0, 0});
    ship_game_music_fade(game);
}

bool ship_game_race_frame_input(ShipGame *game)
{
    ShipGameRace *race = &game->race;
    RosterEntry *entry = &game->entry;
    ship_racer_feedback_configure(&race_racers[race_primary_racer_index].feedback,
                                  race_feedback_enabled(game, race_primary_racer_index, entry->p1_rumble_enabled));
    if (race_secondary_racer_index != -1)
        ship_racer_feedback_configure(&race_racers[race_secondary_racer_index].feedback,
                                      race_feedback_enabled(game, race_secondary_racer_index, entry->p2_rumble_enabled));
    if (race_countdown_running()) race->frame_clock++;
    if ((game->port_settings.values.flags & LINK_SETTINGS_ENABLED) && !race->music_banner &&
        race_racers[race_primary_racer_index].f39c ==
        (void (*)(ViewCamera *, Racer *))(void (*)(void))ship_camera_countdown) {
        race->music_banner = 1;
        race->music_banner_ns = race->music_banner_at = 0;
    }
    race_active_racer = &race_racers[race_primary_racer_index];
    race->speed_class = (int8_t)entry->speed_class;
    ship_game_music_update(game);
    ship_output_rebuild(&race->outputs, &race->particles);
    ship_controller_clear_deferred(&game->hud_packets.point_count);
    if (!race_split_screen)
        ship_effect_banks(&race->effect_banks, 0, entry->track_id, (int16_t)game->frame.index,
                          &race->weather.state, &race->backdrop.state);
    ship_controller_publish(&game->poll, &game->frame);
    race->speed_scale = 0;
    while (ship_controller_take(&game->poll, &game->frame)) race->speed_scale++;
    if (race->speed_scale < 2) race->speed_scale = 2;
    if (game->frame.fixed_race) race->speed_scale = 2;
    if (race->speed_scale > 6) race->speed_scale = 6;
    if (race->timing.ticks == -1) {
        race->speed_scale = 2;
        race->timing.ticks = 0;
    }
    const int32_t racers[] = {race_primary_racer_index, race_secondary_racer_index};
    const bool live_brakes = race->playback_mode == 1 && !game->frontend_result;
    const bool retail_trial = live_brakes && race_phase == 1 && !game->frame.fixed_race &&
        (game->port_settings.values.input_devices & LINK_INPUT_RETAIL_TRIAL);
    uint16_t trial_brakes = 0;
    for (unsigned port = 0; port < (race_split_screen ? 2u : 1u); ++port) {
        Racer *racer = &race_racers[racers[port]];
        if (game->immediate_race_input) {
            uint8_t sample[8] = {0, 0, 0xff, 0xff, 0x80, 0x80, 0x80, 0x80};
            ship_psyz_pad_snapshot(port, sample);
            ship_controller_record(racer->pad_sample, sample);
        } else {
            ship_controller_record(racer->pad_sample, ship_controller_pad(&game->poll, (int32_t)port * 4));
        }
        const bool proportional = live_brakes && (link_settings_brakes(&game->port_settings.values, port) & LINK_BRAKE_ANALOG);
        const uint16_t triggers = proportional ? (game->immediate_race_input
            ? ship_psyz_pad_airbrakes(port) : game->poll.current_airbrakes[port]) : 0;
        race->airbrakes[racers[port]] = ship_control_airbrakes(&game->controls, port, racer->pad_sample, triggers);
        if (retail_trial && !port) {
            trial_brakes = race->airbrakes[racers[port]];
            race->airbrakes[racers[port]] = 0;
        }
    }

    const ShipRecordingPlayback playback = {
        .countdown = &race_countdown_state, .speed_scale = &race->speed_scale,
        .player_handler = (void (*)())(void (*)(void))ship_player_control,
        .ai_handler = (void (*)())(void (*)(void))ship_ai_control,
        .retail_remote = game->frontend.trial.retail_controls,
    };
    const ShipControlFrame control = {
        .racers = race_racers, .ships = race_ships, .count = race_racer_count, .map = &game->controls,
        .countdown = &race_countdown_state, .playback = &playback, .mode = race->playback_mode,
        .phase = race_phase, .viewed = race_primary_racer_index, .remote_target = race_replay_target_index,
        .gate_limit = (uint8_t)race->limits[race->speed_class], .clock = race->frame_clock,
        .link_status = race_link_mode, .link_timeout = &race->link_timeout,
        .edge_pending = &game->frontend.input_pending, .edge_latched = &game->frontend.input_latched,
        .wrecks = race->wrecks,
        .reverse = (void (*)(ViewCamera *, Racer *))(void (*)(void))ship_camera_reverse,
        .chase = (void (*)(ViewCamera *, Racer *))(void (*)(void))ship_camera_player,
        .alternate = (void (*)(ViewCamera *, Racer *))(void (*)(void))ship_camera_alternate,
        .attached = (void (*)(ViewCamera *, Racer *))(void (*)(void))ship_camera_attached,
        .excluded = (void (*)(ViewCamera *, Racer *))(void (*)(void))ship_camera_countdown,
        .retail_trial = retail_trial, .trial_brakes = trial_brakes,
        .native_sticks = (game->port_settings.values.flags & LINK_SETTINGS_ENABLED) != 0,
    };
    ship_control_frame(&control, game->frontend_result);
    if (!ship_game_race_substep_actions(game))
        memset(race->next_hyperthrust, 0, sizeof race->next_hyperthrust);
    if (game->frontend_result != 1) return true;
    Racer *primary = &race_racers[race_primary_racer_index];
    const Racer *secondary = race_split_screen ? &race_racers[race_secondary_racer_index] : NULL;
    if (primary->pressed_pad_buttons != 0 ||
        ship_racer_idle_elapsed(primary, secondary, (uint16_t)race->speed_scale,
                                (uint16_t *)&race->attract_idle_ticks, 1500)) {
        if (primary->pressed_pad_buttons != 0) game->frontend.attract_shown = 0;
        primary->pressed_pad_buttons = 0;
        if (race_secondary_racer_index != -1) race_racers[race_secondary_racer_index].pressed_pad_buttons = 0;
        race->fade_step = 8;
        if (race->fade_value == -1) race->fade_value = 0;
    }
    if (ship_claim_once(&race->quit_claim)) {
        race->fade_step = -16;
        ship_game_race_exit(game, true);
        ship_sound_effect_play(&game->sound, &game->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
        return false;
    }
    return true;
}

/* 80123d20..80123e78: countdown return gates precede device feedback. */
bool ship_game_race_frame_presentation(ShipGame *game)
{
    uint8_t *countdown = &race_countdown_state.exit_timer;
    if (*countdown >= 4) {
        --*countdown;
        if (*countdown == 6) {
            if (race_link_enabled && race_phase != 6)
                game->race.results.advance_race = 1; /* 80175ee4 */
            ship_game_race_exit(game, false);
            return false;
        }
    }
    if (*countdown == 3) {
        ship_game_race_exit(game, true);
        return false;
    }
    if (*countdown == 1 || *countdown == 2) {
        --*countdown;
        if (*countdown == 0) {
            if (race_phase == 6) {
                game->entry.track_id = 1;
                race_phase = 99;
            }
            ship_game_race_exit(game, race_link_mode >= 2);
            return false;
        }
    }
    ship_rumble_state_step(&race_racers[race_primary_racer_index].feedback, 0, game->controller.actuators);
    if (race_split_screen)
        ship_rumble_state_step(&race_racers[race_secondary_racer_index].feedback, 4, game->controller.actuators);
    return true;
}

/* 80123ecc..80123ee4, once per active view, after its rumble step. */
void ship_game_race_view_begin(ShipGame *game)
{
    ship_frame_claim(&game->frame);
    game->hud_packets.buffer = (int16_t)game->frame.index;
    game->race.text_index = (uint32_t)game->frame.primitive_base;
    ship_controller_clear_deferred(&game->hud_packets.point_count);
    if (!race_split_screen)
        ship_effect_banks(&game->race.effect_banks, 0, game->entry.track_id,
                          (int16_t)game->frame.index, &game->race.weather.state, &game->race.backdrop.state);
}

/* 8012ba1c: per-view menu, countdown text or pause, then dim and fade. */
static void race_view_menu(ShipGame *game)
{
    ShipGameRace *race = &game->race;
    if (race_countdown_running()) ship_controller_delay(&game->poll, &game->frame, 0);
    race->dim_step = -8;
    if (ship_scene_on) ship_scene_overlay_layout(SCENE_LAYOUT_MENU);
    if (race_countdown_state.countdown_phase == 3) {
        ship_game_race_countdown_text(game);
    } else if (race_countdown_state.halt == 1 && race_countdown_state.run_on == 0 &&
        race_countdown_state.countdown_phase == 0) {
        /* Buttons held under the pause menu stay masked after it closes. */
        for (unsigned i = 0; i < race_racer_count; ++i) race_racers[i].recording_suppressed_actions = 0xA000;
        ship_sound_reverb_depth(&game->sound.reverb, 0);
        ship_sound_scene_mute(&game->sound, &game->spatial, (ShipSoundPhase){0, 0});
        /* 80137df4 is empty in retail. */
        ship_game_race_pause(game);
    } else if (ship_racers_disabled(race_racers, race->wrecks, race_racer_count))
        ship_game_race_results(game);
    else {
        race->pause_initial = 1;
        race->pause_fields = 0;
    }
    if (ship_scene_on) ship_scene_overlay_layout(SCENE_LAYOUT_SCREEN);
    ShipScreenOverlay dim = {race->dim_value, race->dim_step, 0};
    ship_screen_dim(&game->renderer, &dim, game->display.dither_bits);
    race->dim_value = dim.value;
    race->dim_step = dim.step;
    ShipScreenOverlay fade = {race->fade_value, race->fade_step, (int32_t)race->quit_claim};
    ship_screen_fade(&game->renderer, &fade, game->display.dither_bits);
    race->fade_value = fade.value;
    race->fade_step = fade.step;
    race->quit_claim = (uint32_t)fade.peaked;
    /* Linked after the fade so it draws under it, rising out of black with
     * the fly-by. */
    if (ship_scene_on) ship_scene_overlay_layout(SCENE_LAYOUT_BOTTOM_CENTER);
    ship_game_race_music_banner(game, race_countdown_running());
    if (ship_scene_on) ship_scene_overlay_layout(SCENE_LAYOUT_SCREEN);
}

/* 80123ee4..80124050: view menu/fade, overlay draw environment, camera
 * transform publication and the view's real projection extents. */
void ship_game_race_view_prepare(ShipGame *game, int32_t index)
{
    ShipGameRace *race = &game->race;
    if (--race->frames_left == 0) {
        if (ship_scene_on) ship_scene_overlay_field(true);
        race_view_menu(game);
        if (ship_scene_on) ship_scene_overlay_field(false);
        const unsigned page = game->presentation.page == 0 ? 0 : 1;
        ship_renderer_link(game->renderer.ot, &game->display.overlay[page].dr_env);
        race->frames_left = race->frames;
    }
    Racer *racer = &race_racers[index];
    SetGeomOffset(racer->geom_offset_x, racer->geom_offset_y);
    race->active_camera = racer->camera;
    /* All these views were allocated as full native TransformObject owners. */
    *(TransformObject *)(void *)race->camera.object = *(TransformObject *)(void *)racer->camera->object;
    race_active_racer = racer;
    const unsigned cls = racer_class_index;
    ship_game_projection(&game->game_renderer, racer->camera_left, racer->camera_right,
                          racer_class_projection_width[cls], racer_class_projection_height[cls], racer_class_projection_scale_x[cls], racer_class_projection_scale_y[cls]);
}

void ship_game_race_view_hud(ShipGame *game, int32_t index)
{
    ShipGameRace *race = &game->race;
    Racer *racer = &race_racers[index];
    if (race_countdown_state.exit_timer || !(race_ships[racer->ship_index].flags & 0x40) ||
        race->wrecks[index] != -1)
        return;
    const uint32_t settings = game->port_settings.values.flags;
    const bool precise_clock = ship_scene_on && (settings & LINK_SETTINGS_SIM_MASK) == (1u << LINK_SETTINGS_SIM_SHIFT) &&
        race->playback_mode == 1 && !game->frontend_result;
    if (precise_clock) {
        uint8_t flags = SCENE_HUD_PRECISE;
        if (game->frame.fixed_race && !race_countdown_state.halt && !racer->destroyed && race->timing.delta > 0) {
            const Ship *ship = &race_ships[racer->ship_index];
            if (race_countdown_state.started && ship->lap_number < race->timing.laps + 1)
                flags |= SCENE_HUD_RACE_RUNNING;
            if (ship->handler == ship_player_control || ship->handler == ship_track_return ||
                (ship->handler == ship_ai_control && ship->autopilot_time_left > 0))
                flags |= SCENE_HUD_CHECK_RUNNING;
        }
        ship_scene_hud_timing(flags);
    }
    /* General glyphs share the packet cursor; extended glyphs retain their
     * independent indexed pool, just as in the existing frontend renderer. */
    ShipTextRenderer text = game->fonts.renderer.base;
    text.next = (POLY_FT4 *)game->renderer.packets;
    text.head = game->renderer.ot;
    ShipExtendedTextRenderer *extended = &game->fonts.renderer;
    extended->base.next = game->text_packets + race->text_index;
    extended->base.head = game->renderer.ot;
    ShipHudWidgets widgets = {
        .renderer = &game->renderer, .text = &text, .resources = &game->hud,
        .textures = (const QuadTextureResource *const *)game->texture_table,
        .layout = &ship_hud_retail_layout, .mode = race->hud_mode,
        .dither = game->display.dither_bits, .shade = game->text_shade,
        .tick = race->frame_clock, .phase = race->timing.ticks,
        .screen_mode = race_split_screen, .disabled = race_countdown_state.halt,
        .speed_scale = race->speed_scale, .buffer = game->frame.index,
        .font_override = game->frontend.quit,
        .precise_clock = precise_clock,
    };
    const ShipHudFrame frame = {
        .route = {.circuit = &race->circuit.circuit, .speed = &race_speed_class,
                  .challenge = race_roster_ready, .mirror = event_script_flags},
        .rival = {.circuit = &race->circuit.circuit, .order = race->active,
                  .order_count = race->grid.active_count, .lap_length = race->circuit.lap_length,
                  .slots = race->laps},
        .laps = {.phase = race_phase, .laps = (uint8_t)race->limits[(int8_t)game->entry.speed_class],
                 .replay = race_countdown_state.started},
        .standing = {.phase = race_phase, .clock = race->frame_clock, .target = race_replay_target_index,
                     .game_type = game->challenge.kind, .selection_mode = race_link_mode,
                     .checkpoints = game->entry.checkpoints_enabled, .scores = game->challenge_scores,
                     .tallies = game->challenge_tallies,
                     .messages = (const uint8_t *const *)game->language.strings},
        .extended = extended,
        .reverse_camera = (void (*)(ViewCamera *, Racer *))(void (*)(void))ship_camera_reverse,
        .wrecks = race->wrecks, .energies = race->energy, .fractions = race->energy_fraction,
        .timers5 = race->timers5, .timers11 = race->timers11, .setup = &game->entry,
        .link_target = race_primary_racer_index, .pause = race->fade_value, .view = race->playback_mode,
    };
    ship_hud_draw(&widgets, &frame, race_ships, race_racers, racer, game->frontend_result);
    race->hud_mode = widgets.mode;
    game->text_shade = widgets.shade;
    race->text_index = (uint32_t)(extended->base.next - game->text_packets);
}

void ship_game_race_view_controller(ShipGame *game, int32_t index)
{
    if (race_countdown_state.halt) return;
    ShipGameRace *race = &game->race;
    ShipTextRenderer text = game->fonts.renderer.base;
    text.next = (POLY_FT4 *)game->renderer.packets;
    text.head = game->renderer.ot;
    ShipExtendedTextRenderer *extended = &game->fonts.renderer;
    extended->base.next = game->text_packets + race->text_index;
    extended->base.head = game->renderer.ot;
    ShipMenuText menu = {
        .text = &text, .messages = (const uint8_t *const *)game->language.strings,
        .columns = race->menu_columns, .rows = race->menu_rows,
        .link_mode = race_split_screen, .font_override = game->frontend.quit,
    };
    ShipRaceMenu session = {
        .text = &menu, .racers = race_racers, .setup = &game->entry,
        .countdown = &race_countdown_state, .primary = race_primary_racer_index,
        .count = race_racer_count, .recording_mode = &race->playback_mode,
    };
    ShipPauseMenu controller = {
        .race = &session, .extended = extended, .ships = race_ships,
        .wrecks = race->wrecks, .speed = race->speed_scale,
        .split = race_split_screen, .secondary = race_secondary_racer_index, .remote_primary = race_remote_primary_index,
        .link_status = race_link_mode, .help = game->language.strings[0x10a], /* 8017c344 */
        .shade = game->text_shade,
    };
    ship_menu_controller(&controller, index);
    game->renderer.packets = (uint8_t *)text.next;
    race->text_index = (uint32_t)(extended->base.next - game->text_packets);
}

void ship_game_race_view_droid(ShipGame *game)
{
    ShipGameRace *race = &game->race;
    const ShipEventContext context = {
        .gte = &game->gte, .textures = &game->textures,
        .sound = &game->sound, .spatial = &game->spatial,
        /* Event IDs 43..46 are mono assets: mode 2 never reads phase. */
        .sound_phase = {0, 0}, .texture_base = game->assets.droid_base,
        .phase_id = race->active_camera->section->route,
        .display_page = (int16_t)game->presentation.page, .mirrored = event_script_flags,
        .track_index = (uint8_t)((uint32_t)game->entry.startup_tag >> 16),
        .track_kind = game->entry.track_id,
    };
    if (ship_droid_draw(&context, &game->droid, race_racers,
                        &game->game_renderer, &race->model_queue) != SHIP_EVENT_OK) {
        fprintf(stderr, "[G] event divisor BREAK 7 in rescue-droid dispatch: 800e7428\n");
        abort();
    }
}

/* A view's effect pass through `effects`, into the given record state and
 * retained packets. */
typedef struct {
    ShipSpawnEffects *spawn;
    ShipDebrisEffects *debris;
    TILE *weather_tiles, *backdrop_tiles;
    TILE_1 *weather_dots;
    POLY_G4 *backdrop_quads;
    const ShipRaceStepView *saved;
    const SceneRacePlayer *eye;
} RaceEffectState;

static void race_effects_draw(ShipGame *game, ShipEffects *effects, const RaceEffectState *state)
{
    ShipGameRace *race = &game->race;
    /* The native pass already owns tile triples, bank styles, depth cue,
     * spawn rotation and draw modes. Capture it as one replaceable batch.
     * Other effects still use their PAL-relative scene anchors. */
    bool pool = !race_split_screen && (game->entry.track_id == 4 || game->entry.track_id == 6);
    if (ship_scene_classic && !pool)
        for (unsigned i = 0; i < 4; ++i) pool |= state->spawn->records[i].life > 0;
    const bool scratch = pool && state->saved && ship_scene_classic;
    const bool batch = scratch || (pool && ship_scene_classic_live);
    ShipOrderingTag *ot = effects->renderer->ot;
    const unsigned buffer = scratch ? state->saved->buffer : (unsigned)game->frame.index;
    if (scratch) {
        memset(ot, 0, SCENE_CLASSIC_BUCKETS * sizeof *ot);
        cosmetic_random = state->saved->pool_random;
        const SceneRacePlayer *eye = state->eye;
        if (eye) {
            ViewObject *object = effects->camera->object;
            object->x = eye->camera[0];
            object->y = eye->camera[1];
            object->z = eye->camera[2];
            const ShipSceneCamera *base = &state->saved->scene;
            int16_t rotation[3][3];
            for (unsigned a = 0; a < 3; ++a)
                for (unsigned k = 0; k < 3; ++k) {
                    const float x = eye->camera_rotation[3*a+k];
                    rotation[a][k] = (int16_t)(x + (x < 0 ? -0.5f : 0.5f));
                }
            ship_world_projection(effects->renderer->gte, rotation,
                eye->camera_screen ? eye->camera_aspect : base->aspect,
                eye->camera_screen ? eye->camera_screen : base->screen,
                eye->camera_screen ? eye->camera_distance : base->distance);
        }
    } else if (batch) {
        ship_scene_classic_runs(ot, SCENE_CLASSIC_MIDDLE);
        ship_scene_classic_mark(ot);
    }
    const ShipSpawnFrame spawn = {
        .frames = (const QuadTextureResource *const *)game->assets.effects.frames,
        .fades = (const QuadTextureResource *const *)game->assets.effects.fades,
        .spark = game->assets.effects.sparks[4], .ships = race_ships,
        .random_state = &cosmetic_random,
        .aspect = race->effect_aspect, .buffer = buffer,
        .stepped = race->effects_update.step.count > 1,
    };
    ship_effect_spawns(effects, state->spawn, &spawn);
    if (!race_split_screen) {
        if (game->entry.track_id == 4) {
            const ShipWeatherEffects weather = {
                .lanes = &race->weather.state, .tiles = state->weather_tiles,
                .dots = state->weather_dots, .buffer = buffer,
                .random_state = &cosmetic_random,
            };
            ship_effect_weather(effects, &weather);
        } else if (game->entry.track_id == 6) {
            const ShipBackdropEffects backdrop = {
                .state = &race->backdrop.state,
                .tiles = state->backdrop_tiles,
                .tile_offset = race->effect_banks.tile,
                .quads = state->backdrop_quads + race->effect_banks.quad,
                .lifetimes = &race->backdrop.lifetimes,
            };
            ship_effect_backdrop(effects, &backdrop);
        }
    }
    if (batch) {
        ship_scene_classic_runs(ot, SCENE_CLASSIC_POOL);
        if (!scratch) ship_scene_classic_mark(ot);
        else if (state->eye) {
            *effects->camera->object = state->saved->object;
            Gte *g = effects->renderer->gte;
            for (unsigned i = 0; i < 8; ++i) gte_write_ctrl(g, i, gte_read_ctrl(&state->saved->gte, i));
            gte_write_ctrl(g, 26, gte_read_ctrl(&state->saved->gte, 26));
        }
    }
    state->debris->buffer = game->frame.index;
    ship_effect_debris(effects, state->debris);
    const uint8_t *first = effects->renderer->packets;
    ship_effect_events(effects, spawn.stepped ? &race->effects_update.births : NULL);
    ship_effect_particles(effects);
    if (race->full_effects && ship_scene_on) {
        /* Record only. Never allocate packets or touch the live GTE/shared
         * scratch, including when replaying the pool for another view. */
        ShipFullEffects *full = race->full_effects;
        Gte gte = *effects->renderer->gte;
        ShipRenderer renderer = *effects->renderer;
        ShipEffects extra = {
            .renderer = &renderer, .camera = effects->camera, .dither = effects->dither,
            .particle_texture = effects->particle_texture, .event_texture = effects->event_texture,
            .event_texture_two = effects->event_texture_two, .circuit = effects->circuit,
            .particle_templates = {effects->particle_templates[0], effects->particle_templates[1]},
            .particles = full->puffs, .particle_lifetimes = full->particles.lifetimes,
            .particle_walls = full->particles.walls, .events = full->events.records,
            .event_lifetimes = full->events.lifetimes, .event_mask = &full->events.mask,
        };
        renderer.gte = &gte;
        renderer.shared = extra.scratch;
        ship_full_lines(&extra, &full->debris);
        ship_full_sprites(&extra);
    }
    if (!state->saved && (ship_scene_classic_live || ship_scene_classic_full)) {
        /* Sprites use the packet arena; debris uses triple-buffered banks. */
        ship_scene_classic_replace(first, effects->renderer->packets);
        const ShipDebrisEffects *d = state->debris;
        ship_scene_classic_replace(d->lines, d->lines + SCENE_DEBRIS_COUNT * 3);
        if (d->trails_enabled)
            ship_scene_classic_replace(d->trail_lines, d->trail_lines + SCENE_DEBRIS_TRAILS * 3);
    }
}

void ship_game_race_view_effects(ShipGame *game)
{
    ShipGameRace *race = &game->race;
    ShipEffects *effects = &race->effects;
    effects->camera = race->active_camera;
    effects->dither = game->display.dither_enabled;
    const bool stepped = race->effects_update.step.count > 1;
    if (stepped && ship_scene_on && race->step_view_count < 2) {
        ShipRaceStepView *view = &race->step_views[race->step_view_count++];
        view->gte = *game->renderer.gte;
        view->pool_random = cosmetic_random;
        view->buffer = game->frame.index;
        view->camera = *effects->camera;
        view->object = *effects->camera->object;
        view->scene = ship_scene_open_camera();
        view->scene_view = ship_scene_open_view();
        view->viewed = (unsigned)race_active_racer->ship_index;
    }
    ship_scene_effects_stepped(stepped);
    race_effects_draw(game, effects, &(RaceEffectState){
        .spawn = &race->spawn, .debris = &race->debris,
        .weather_tiles = race->weather.tiles, .backdrop_tiles = race->backdrop.tiles,
        .weather_dots = race->weather.dots, .backdrop_quads = race->backdrop.quads,
    });
    ship_scene_effects_stepped(false);
}

void ship_game_race_step_effects(ShipGame *game, const SceneRaceMotion *motion)
{
    ShipGameRace *race = &game->race;
    const unsigned phase = motion->phase;
    if (!ship_scene_on || race->effects_update.step.count < 2 || !race->step_view_count) return;
    /* Copies of everything the pass writes. Packet counts are those of
     * weather_init, backdrop_init and ship_effect_debris_init. */
    static ShipOrderingTag ot[1074];
    static uint8_t packets[256 * 1024];
    static TILE weather_tiles[416], backdrop_tiles[514];
    static TILE_1 weather_dots[402];
    static POLY_G4 backdrop_quads[74];
    static LINE_G2 lines[SCENE_DEBRIS_COUNT * 3];
    static LINE_G4 trail_lines[SCENE_DEBRIS_TRAILS * 3];
    static ShipEffects effects;
    static ShipSpawnEffects spawn;
    static ShipDebrisEffects debris;
    if (game->entry.track_id == 4) {
        memcpy(weather_tiles, race->weather.tiles, sizeof weather_tiles);
        memcpy(weather_dots, race->weather.dots, sizeof weather_dots);
    } else if (game->entry.track_id == 6) {
        memcpy(backdrop_tiles, race->backdrop.tiles, sizeof backdrop_tiles);
        memcpy(backdrop_quads, race->backdrop.quads, sizeof backdrop_quads);
    }
    Gte *gte = game->renderer.gte;
    const Gte saved = *gte;
    const uint32_t random = cosmetic_random;
    ship_scene_step_begin(phase);
    for (unsigned v = 0; v < race->step_view_count; ++v) {
        const ShipRaceStepView *view = &race->step_views[v];
        *gte = view->gte;
        ViewObject object = view->object;
        ViewCamera camera = view->camera;
        camera.object = &object;
        ShipRenderer renderer = game->renderer;
        renderer.ot = ot;
        renderer.packets = packets;
        effects = race->effects;
        effects.renderer = &renderer;
        effects.camera = &camera;
        spawn = race->spawn;
        debris = race->debris;
        debris.lines = lines;
        debris.trail_lines = trail_lines;
        ship_scene_step_view(view->scene_view, &view->scene);
        const SceneRacePlayer *eye_motion = NULL;
        for (unsigned p = 0; p < SCENE_RACE_PLAYERS; ++p)
            if (motion->player[p].view == view->scene_view + 1) eye_motion = &motion->player[p];
        /* Match Classic's cut rule: the retained world still covers only
         * the captured hemisphere, even if a live eye has turned around. */
        const int16_t *forward = view->scene.rotation + 6;
        const float *dir = eye_motion ? eye_motion->camera_rotation + 6 : NULL;
        const bool cut = dir && dir[0]*forward[0] + dir[1]*forward[1] + dir[2]*forward[2] <= 0;
        race_effects_draw(game, &effects, &(RaceEffectState){
            .spawn = &spawn, .debris = &debris,
            .weather_tiles = weather_tiles, .backdrop_tiles = backdrop_tiles,
            .weather_dots = weather_dots, .backdrop_quads = backdrop_quads,
            .saved = view, .eye = cut ? NULL : eye_motion,
        });
        ship_game_race_step_view_trails(game, &camera, view->viewed, phase);
        /* Director rendering restores the driving camera after the PAL draw.
         * Project onto the road below the same eye that produced the shot. */
        const ViewCamera *live = race->director ? &race->watch[view->scene_view].camera :
                                                 race_racers[view->viewed].camera;
        const int32_t offset[] = {live->object->x, live->object->y, live->object->z};
        const int32_t *eye = eye_motion ? eye_motion->camera : offset;
        ship_game_race_scene_reflections(game, &effects, view, eye, live->section, phase);
    }
    ship_scene_step_end();
    *gte = saved;
    cosmetic_random = random;
}

/* 800f7eb8: orange indicators over eligible other ships. */
static void race_ship_indicators(ShipGame *game)
{
    ShipGameRace *race = &game->race;
    if (race->playback_mode == 2) return;
    const ViewObject *camera = race->active_camera->object;
    const unsigned player = race_active_racer->ship_index;
    static const int8_t corners[7][2] = {
        {-16, -16}, {16, -16}, {-16, -9}, {16, -9},
        {-16, -9}, {16, -9}, {0, 8},
    };
    for (unsigned i = 0; i < game->entry.entrant_count; ++i) {
        const int32_t index = race->grid_order[i];
        const Ship *ship = &race_ships[index];
        if (!(ship->flags & 0x40) || race->wrecks[i] != -1 ||
            !ship_racer_type_zero(race_racers, index) || index == (int32_t)player ||
            (ship->flags_ec & 0x10000) ||
            !ship_racer_effect_bit(race_racers, (int32_t)player, ship->view_mask))
            continue;
        const int16_t x = (uint16_t)ship->pos.vx + (uint16_t)camera->x;
        const int16_t y = (uint16_t)ship->pos.vy + (uint16_t)camera->y - 256u;
        const int16_t z = (uint16_t)ship->pos.vz + (uint16_t)camera->z;
        ship_gte_vector(&game->gte, 0, x, y, z);
        gte_execute(&game->gte, 0x4a180001);
        const uint32_t depth = gte_read_data(&game->gte, 19);
        if (depth < 701) continue;
        const int32_t scale = 0x400000u / depth;
        const uint32_t sxy = gte_read_data(&game->gte, 14);
        int16_t xy[4][2];
        for (unsigned j = 0; j < 4; ++j) {
            xy[j][0] = (uint16_t)sxy + ((corners[j][0] * scale) >> 11);
            xy[j][1] = (uint16_t)(sxy >> 16) + ((corners[j][1] * scale) >> 11);
        }
        const CVECTOR color = {255, 165, 0, 0};
        POLY_F4 *quad = ship_effect_flat_quad(&game->renderer, xy, color, 0);
        for (unsigned j = 0; j < 3; ++j) {
            xy[j][0] = (uint16_t)sxy + ((corners[j + 4][0] * scale) >> 11);
            xy[j][1] = (uint16_t)(sxy >> 16) + ((corners[j + 4][1] * scale) >> 11);
        }
        POLY_F3 *triangle = ship_effect_flat_triangle(&game->renderer, xy, color, 0);
        ship_renderer_link(game->renderer.ot, quad);
        ship_renderer_link(game->renderer.ot, triangle);
        if (ship_scene_on) {
            const int16_t anchor[3] = {x, y, z};
            const SceneEffectCamera view = ship_scene_effect_camera(&game->gte);
            ship_scene_overlay_check(&view, anchor, sxy, "ship indicator");
            for (unsigned part = 0; part < 2; part++) {
                SceneOverlay draw = {.corners = 4 - part, .anchor = {x, y, z}};
                /* Classic applies the depth scale after live projection. */
                const int32_t size = ship_scene_classic_live ? 2048 : scale;
                if (ship_scene_classic_live) draw.target_ship = index+1;
                for (unsigned k = 0; k < draw.corners; k++)
                    for (unsigned a = 0; a < 2; a++) draw.xy[k][a] = (corners[part * 4 + k][a] * size) >> 11;
                ship_overlay_color(&draw, color);
                ship_scene_overlay(&draw, &view);
                if (ship_scene_classic_live)
                    ship_scene_classic_patch(part ? (void *)triangle : (void *)quad,
                                             SCENE_PATCH_INDICATOR, ship_scene_overlay_count()-1);
            }
        }
    }
}

/* 8012268c's remaining producers before billboard projection. */
void ship_game_race_view_tail(ShipGame *game, int32_t index)
{
    ShipGameRace *race = &game->race;
    const Racer *racer = &race_racers[index];
    const Ship *viewed = &race_ships[racer->ship_index];
    race->billboards.block_insertion = race_countdown_state.halt == 1;
    const ShipRouteMarkerDraw markers = {
        .billboards = &race->billboards,
        .parent = (TransformObject *)(void *)race->active_camera->object,
        .control = race->timing.ticks, .disabled = race_countdown_state.halt,
        .route_option = game->entry.checkpoints_enabled, .game_mode = race_phase,
    };
    ship_route_markers_draw(&game->game_renderer, &race->model_queue, racer->local_view_slot,
        race->route_marker_count, race->route_markers, race->route_models, &markers);
    ship_lock_on_targets(race->locks, race_ships, race_active_racer->ship_index,
        race->active_camera, race->effect_aspect, &game->gte,
        ship_scene_on ? race->lock_overlays : NULL);
    if (!game->race_menu.hide_hud && racer->f39c != (void (*)(ViewCamera *, Racer *))(void (*)(void))ship_camera_reverse) {
        ship_effect_lock_on(&game->renderer, &race_ships[index], &race->locks[index],
            game->models.second, race->playback_mode,
            race_active_racer->f39c == (void (*)(ViewCamera *, Racer *))(void (*)(void))ship_camera_reverse,
            ship_scene_on ? race->lock_overlays[index] : NULL);
        if (viewed->pickup == 3 && viewed->target[0] != -1) {
            const ShipMarkerEffects target = {
                .textures = (const QuadTextureResource *const *)game->texture_table,
                .phase = race->models.phases, .energy = race->energy,
                .texture_base = game->models.pickup_base,
                .green = *ship_executable_at(&game->executable, 0x8016eae7, 1),
                .blue = *ship_executable_at(&game->executable, 0x8016eae7, 1),
            };
            ship_effect_marker(&race->effects, &target, race_ships, viewed->target[0], 0);
        }
    }
    const ShipEventContext dispatch = {
        .gte = &game->gte, .textures = &game->textures,
        .sound = &game->sound, .spatial = &game->spatial,
        /* The dispatcher reports only mono event sounds 43..46. */
        .sound_phase = {0, 0}, .texture_base = (uint16_t)race->animations.texture_base,
        .phase_id = race->active_camera->section->route,
        .display_page = (int16_t)game->presentation.page, .mirrored = event_script_flags,
        .track_index = (uint8_t)((uint32_t)game->entry.startup_tag >> 16),
        .track_kind = game->entry.track_id,
    };
    const ShipEventFrame frame = {
        .full = race->replay.checkpoint_running ? race->full_effects : NULL,
        .last_view = !race_split_screen ||
                     (index >= race_primary_racer_index && index >= race_secondary_racer_index),
        .dispatch = &dispatch, .sound_geometry = &game->sound_geometry,
        .game = &game->game_renderer, .models = &race->model_queue,
        .particles = &race->particles, .events = race->event_records,
        .random_state = &cosmetic_random,
        .mode = racer->local_view_slot, .walk_mode = game->frontend_result,
        .timer_step = race->speed_scale * 20,
    };
    if (ship_event_scene_step(&race->events, &race->animations, &frame) != SHIP_EVENT_OK) {
        fprintf(stderr, "[G] event divisor BREAK 7 in scene dispatch: 800e7428\n");
        abort();
    }
    if (!game->race_menu.hide_hud && (viewed->flags & 0x40) && race->wrecks[index] == -1)
        race_ship_indicators(game);
    if (race->effects_update.lightning)
        ship_effect_screen_shade(&game->renderer, race_active_racer->drawenv_page_0,
            &cosmetic_random, (CVECTOR){128, 128, 128, 0});
}

/* 801415f4..800eea44: finish the actual billboard/model batches, then
 * choose the directional roof/sky background before submitting this view. */
void ship_game_race_view_flush(ShipGame *game)
{
    ShipGameRace *race = &game->race;
    ShipBillboards *billboards = &race->billboards;
    ViewCamera *camera = race->active_camera;
    billboards->stamp = game->game_renderer.frame;
    billboards->aspect = game->game_renderer.aspect;
    billboards->screen = game->game_renderer.screen;
    billboards->distance = game->game_renderer.distance;
    billboards->hold_effects = !race_countdown_running();
    ship_billboards_submit(&game->renderer, billboards, camera);
    ship_game_render_models(&game->game_renderer, &race->model_queue);
    if (race->effects_update.lightning) return;
    if (game->entry.track_id >= 9 && game->entry.track_id <= 12) {
        ship_frame_color(&game->frame, scene_clear_red, scene_clear_green, scene_clear_blue);
        return;
    }
    uint32_t covered = camera->section->flags & 0xc0;
    if (covered != 0 && covered != 0xc0) {
        const Circuit *circuit = &race->circuit.circuit;
        const TrackFace *face = &circuit->faces[camera->section->face];
        while (!(face->flags & 1)) ++face;
        const TrackPoint *a = &circuit->points[face->point[0]];
        const TrackPoint *b = &circuit->points[face->point[1]];
        const int16_t dx = (uint16_t)a->vx - (uint16_t)b->vx;
        const int16_t dz = (uint16_t)a->vz - (uint16_t)b->vz;
        const int32_t angle = ship_angle_fold(camera->rot[0] - ratan2(dx, dz));
        covered = camera->section->flags & ((uint32_t)(angle + 1024) < 2048 ? 0x40 : 0x80);
    }
    if (covered) {
        ship_frame_color(&game->frame, 0, 0, 0);
    } else {
        ShipOrderingTag *ordering = game->renderer.ot;
        /* Retail inserts at byte offset 0x10c4 of the 32-bit OT. */
        game->renderer.ot = ordering + 0x431;
        if (ship_scene_on && game->frame.skip_scene_draw && !ship_scene_check_projection())
            game->renderer.defer_sky = &game->frame.buffers[game->frame.index].sky;
        ship_scene_submit(&game->renderer, &scene_grid_primitives[game->frame.index],
            (TransformObject *)(void *)camera->object->rotation, camera->rot,
            game->game_renderer.aspect, game->game_renderer.distance);
        if (ship_scene_classic) ship_scene_classic_mark_sky(game->renderer.ot);
        game->renderer.defer_sky = NULL;
        game->renderer.ot = ordering;
        /* Bind the shared scene routine's actual clear-color result
         * to the executable's typed frame owner. */
        ship_frame_color(&game->frame, frame_clear_red, frame_clear_green, frame_clear_blue);
    }
}

void ship_game_race_view_submit(ShipGame *game, int32_t index)
{
    ship_frame_draw(&game->presentation, index);
    game->race.first_view = 0;
}

/* 8012268c's post-view listener snapshots, sound commit, real page flip and
 * PAL wait. Return the original inner-loop break condition to its caller. */
bool ship_game_race_frame_end(ShipGame *game)
{
    const unsigned count = race_split_screen ? 2 : 1;
    for (unsigned i = 0; i < count; ++i) {
        const Racer *racer = &race_racers[i ? race_secondary_racer_index : race_primary_racer_index];
        const ViewObject *camera = racer->camera->object;
        ShipSoundTracking *tracking = &game->sound_geometry.tracking[i];
        tracking->changed = 0;
        tracking->previous_handler = racer->f39c;
        tracking->previous_position[0] = camera->x;
        tracking->previous_position[1] = camera->y;
        tracking->previous_position[2] = camera->z;
    }
    ship_frame_present(&game->presentation, &game->resources.loading);
    if (game->race.exit_pending && race_countdown_state.run_on == 0) return true;
    if (race_countdown_state.run_on) --race_countdown_state.run_on;
    return false;
}
