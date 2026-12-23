/* Retail 8012abe8. Game-code notice: src/game/UPSTREAM_NOTICE. */
#include "game_main.h"
#include "cheats.h"
#include "game_state.h"
#include "ai_control.h"
#include "pause_menu.h"
#include "racer_effects.h"
#include "race_result.h"
#include "records_screen.h"
#include "league_standings.h"
#include "challenge_summary.h"
#include "sound_reverb.h"
#include "frontend_state.h"
#include "cpu_profile.h"
#include "pal.h"

extern const char challenge_alphabet_e[40], challenge_alphabet[40];

static uint32_t race_name_code(void *context, const uint8_t code[9], const uint8_t *const codes[15])
{
    return ship_cheats_code(context, code, codes);
}

/* The menus' retail tables, once. */
static void race_menu_load(ShipGameRaceMenu *state, const ShipExecutableData *exe)
{
    if (state->cursor) return;
    for (unsigned i = 0; i < 15; ++i)
        state->codes[i] = ship_executable_at(exe, ship_executable_word(exe, 0x80173a3c + i * 4), 9);
    state->best_mark = ship_executable_at(exe, 0x8016e1e0, 2);
    state->cursor = ship_executable_at(exe, 0x8016e1e4, 2);
    state->speed_names = (const char (*)[8])ship_executable_at(exe, 0x801749b8, 64);
    state->tracks = (const char (*)[8][64])ship_executable_at(exe, 0x801749f8, 2048);
    state->teams = (const char (*)[64])ship_executable_at(exe, 0x80175378, 512);
    _Static_assert(sizeof(ChallengeSettings) == 18, "initialized challenge table layout");
    state->settings = (const ChallengeSettings (*)[4][8])ship_executable_at(exe, 0x801734cc, 2 * 4 * 8 * 18);
}

static void race_music_label(const void *game, unsigned track, ShipMusicLabel kind, char *text, size_t size)
{
    ship_game_music_label(game, track, kind, text, size);
}

static bool race_music_choose(void *game, const ShipMenuInput *input)
{
    return ship_game_music_choose(game, input);
}

void ship_game_race_pause(ShipGame *game)
{
    static const int32_t labels[3][6] = {
        {0xd5, 0xd6, 0xda, 0x119, 0, 0},
        {0xd4, 0xd7, 0xd5, 0xd6, 0xd8, 0x119},
        {0xd4, 0xd5, 0xd6, 0x119, 0, 0},
    };
    static const int32_t counts[3] = {4, 6, 4};
    ShipGameRace *race = &game->race;
    ShipGameRaceMenu *state = &race->results;
    race_menu_load(state, &game->executable);
    char song[sizeof(ShipMusicTags) + 4] = "";
    if ((game->port_settings.values.flags & LINK_SETTINGS_ENABLED) && game->music_track >= 2)
        ship_game_music_song(game, game->music_track, song, sizeof song, true);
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
    ShipMenuInput input = {
        .racers = race_racers, .selected = race_active_racer, .countdown = &race_countdown_state,
        .count = race_racer_count, .primary = race_primary_racer_index,
        .frontend = (uint8_t)game->frontend.menu_input,
        .repeat = game->frontend.input_latched, .analog = &game->frontend.input_pending,
    };
    ship_menu_take_tap(&input, &game->frontend.menu_tap);
    ShipRaceMenu session = {
        .input = &input, .text = &menu, .racers = race_racers, .setup = &game->entry,
        .countdown = &race_countdown_state, .records = game->assets.weapons,
        .sound = &game->sound, .spatial = &game->spatial, .primary = race_primary_racer_index,
        .count = race_racer_count, .link = &race_link_enabled, .phase = &race_phase,
        .recording_mode = &race->playback_mode, .level = &race->dim_step,
        .selection = &state->selection, .confirmation = &state->confirmation,
        .fade = &race->fade_value, .options = &state->options,
        .statistics = &state->statistics, .course = &state->course,
        .course_yes = &state->course_yes, .page = &race->menu_page,
        .claimed = &race->quit_claim, .exit_pending = (uint8_t *)&race->exit_pending,
        .music = &state->music, .effects = &state->effects, .track = &state->track,
        .confirm_touch_view = game->frame.pause_menu && state->confirmation
            ? SHIP_MENU_PAUSE_CONFIRM + state->action : 0,
    };
    const uint32_t update = ++game->race_menu.updates;
    const int32_t halt = race_countdown_state.halt;
    const unsigned ports = race_split_screen ? 2 : 1;
    const int32_t players[] = {race_primary_racer_index, race_secondary_racer_index};
    if (game->race_menu.blind) {
        const LinkRaceResume *r = &game->race_menu.resume;
        if (update == r->update && race->fade_value == -1) {
            for (unsigned i = 0; i < ports; ++i) {
                Racer *racer = &race_racers[players[i]];
                racer->held_pad_buttons = (uint16_t)(r->held >> (i * 16));
                racer->flags_0c = r->controls[i];
            }
            race->dim_value = r->dim;
            race->dim_step = r->dim_step;
            ship_menu_action(&session, SHIP_MENU_BACK_TO_RACE);
        } else if (race->fade_value == -1) {
            race->dim_step = 8;
        }
        return;
    }
    ShipPauseMenu pause = {
        .race = &session, .extended = extended, .ships = race_ships,
        .wrecks = race->wrecks, .speed = race->speed_scale,
        .split = race_split_screen, .secondary = race_secondary_racer_index, .remote_primary = race_remote_primary_index,
        .link_status = race_link_mode, .help = game->language.strings[0x10a],
        .cursor = state->cursor, .clock = race->timing.clock, .shade = game->text_shade,
        .labels = labels, .counts = counts, .initial = &race->pause_initial,
        .option = &state->option,
        .track_count = game->playlist.count + 1, .music_label = race_music_label, .music_data = game,
        .music_choose = race_music_choose,
        .playing = song, .playing_fields = race->pause_fields++,
        .music_folder = &game->music_folder, .saved_music_folder = game->saved_music_folder,
        .music_extended = &game->music_extended, .saved_music_extended = game->saved_music_extended,
        .controller_frames = &race->pause_frames,
        .dispatch = &state->action, .statistics_page = &state->statistics_page,
        .profile = ship_cheats_profile(game), .challenge = &game->challenge, .settings = state->settings,
        .course = state->next_course, .challenge_slot = &state->challenge_slot,
        .challenge_group = &state->challenge_group, .advance_race = &state->advance_race,
        .advance_challenge = &state->advance_challenge, .course_state = &state->course_state,
        .remote_track = &game->challenge_tallies[0x1f], .speed_names = state->speed_names,
        .tracks = state->tracks, .teams = state->teams,
        .summary_texture = game->models.texture_base + 2,
        .standings = state->standings, .saved_scores = state->saved_scores,
        .pilot_names = game->frontend.player_names,
        .autopilot = (void (*)())ship_ai_control,
        .port_settings = game->port_settings.values.flags & LINK_SETTINGS_ENABLED ? &game->port_settings : NULL,
        .touch = game->frame.pause_menu,
    };
    ShipPortSettings *settings = &game->port_settings;
    const bool was_open = settings->open;
    const bool fast = (settings->values.flags & LINK_SETTINGS_FAST_MENU) != 0;
    ShipSettingsPage section = settings->page;
    if (!was_open) {
        const bool options_open = state->options;
        ship_menu_pause(&pause);
        if (!options_open && state->options) {
            game->saved_music_folder = game->music_folder;
            game->saved_music_extended = game->music_extended;
        }
        section = settings->page;
    }
    if (was_open && fast && ship_port_settings_input(game, section, &input, true) == SHIP_SETTINGS_BACK) {
        const ShipSettingsPage parent = ship_settings_parent(section);
        if (parent != SHIP_SETTINGS_OPTIONS) {
            settings->page = parent;
        } else {
            settings->open = false;
            settings->row = 0;
            ShipMenuInput no_input = {.selected = input.selected, .analog = input.analog, .repeat = 1};
            session.input = &no_input;
            state->action = ship_menu_choices(&pause, 1);
            ship_text_extended_string(extended, pause.help, 28, 236, 8, 7, game->text_shade);
        }
    }
    if ((was_open || fast) && settings->open) {
        race->dim_step = 8;
        ship_port_settings_draw(game, settings->page, extended, &menu);
        ship_port_settings_hint(game, extended, true, 28, 218, 7);
        if (was_open)
            ship_text_extended_string(extended, pause.help, 28, 236, 8, 7, game->text_shade);
        if (!fast && ship_port_settings_input(game, section, &input, true) == SHIP_SETTINGS_BACK) {
            const ShipSettingsPage parent = ship_settings_parent(section);
            if (parent != SHIP_SETTINGS_OPTIONS)
                settings->page = parent;
            else {
                settings->open = false;
                settings->row = 0;
            }
        }
    }
    state->next_course = pause.course;
    game->renderer.packets = (uint8_t *)text.next;
    race->text_index = (uint32_t)(extended->base.next - game->text_packets);
    if (halt == 1 && race_countdown_state.halt == 0 && !game->race_menu.resumed.update) {
        LinkRaceResume r = {.update = update, .dim = race->dim_value, .dim_step = race->dim_step};
        for (unsigned i = 0; i < ports; ++i) {
            const Racer *racer = &race_racers[players[i]];
            r.held |= (uint32_t)racer->held_pad_buttons << (i * 16);
            r.controls[i] = racer->flags_0c;
        }
        game->race_menu.resumed = r;
    }
}

void ship_game_race_countdown_text(ShipGame *game)
{
    ShipGameRace *race = &game->race;
    ShipExtendedTextRenderer *extended = &game->fonts.renderer;
    extended->base.next = game->text_packets + race->text_index;
    extended->base.head = game->renderer.ot;
    ship_menu_countdown(&race_countdown_state, &race->dim_step, extended,
                        game->language.strings[0x109], game->language.strings[0xea],
                        race->menu_columns[0], race->menu_rows[3], race->menu_rows[4], game->text_shade);
    race->text_index = (uint32_t)(extended->base.next - game->text_packets);
}

/* The playing track rises from the bottom edge with the fly-by, holds for
 * three seconds of wall clock and sinks again; the pause menu stops it. */
void ship_game_race_music_banner(ShipGame *game, bool running)
{
    enum { RISE = 11, LEFT = 16, RIGHT = 496, SLIDE_MS = 300, HOLD_MS = 3000, FIELD_MS = 20 };
    const uint64_t ms = 1000000, slide = SLIDE_MS * ms, end = (2 * SLIDE_MS + HOLD_MS) * ms;
    ShipGameRace *race = &game->race;
    if (race->music_banner != 1) return;
    /* Named native recordings check Classic pixels. Their fly-by must not
     * depend on how fast the host records or plays the fields. */
    const uint64_t now = game->port_settings.values.input_devices & LINK_INPUT_SIM_LOCKED
        ? ship_psyz_clock()->fields * FIELD_MS * ms : ship_cpu_now();
    if (running && race->music_banner_at) race->music_banner_ns += now - race->music_banner_at;
    race->music_banner_at = now;
    const uint64_t shown = race->music_banner_ns;
    if (shown >= end) {
        race->music_banner = 2;
        return;
    }
    if (!running || game->music_track < 2 || game->race_menu.hide_hud) return;
    char song[sizeof(ShipMusicTags) + 4];
    ship_game_music_song(game, game->music_track, song, sizeof song, true);
    if (!song[0]) return;
    const float t = (float)(shown < slide ? shown : shown > end - slide ? end - shown : slide) / (float)slide;
    const int32_t y = 256 - (int32_t)(t * t * (3 - 2 * t) * RISE + 0.5f);
    ShipExtendedTextRenderer *extended = &game->fonts.renderer;
    extended->base.next = game->text_packets + race->text_index;
    extended->base.head = game->renderer.ot;
    const int32_t width = ship_text_side_width(extended, (const uint8_t *)song, 7);
    const int32_t x = 256 - 2 - width / 2;
    ship_text_side_marquee(extended, (const uint8_t *)song, x < LEFT ? LEFT : x, RIGHT, y, 7,
                           game->text_shade,
                           shown > slide ? (unsigned)((shown - slide) / (FIELD_MS * ms)) : 0);
    race->text_index = (uint32_t)(extended->base.next - game->text_packets);
}

void ship_game_race_results(ShipGame *game)
{
    static const int32_t labels[3][6] = {
        {0xd5, 0xd6, 0xda, 0x119, 0, 0},
        {0xd4, 0xd7, 0xd5, 0xd6, 0xd8, 0x119},
        {0xd4, 0xd5, 0xd6, 0x119, 0, 0},
    };
    static const int32_t counts[3] = {4, 6, 4};
    ShipGameRace *race = &game->race;
    ShipGameRaceMenu *state = &race->results;
    race_menu_load(state, &game->executable);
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
    ShipMenuInput input = {
        .racers = race_racers, .selected = race_active_racer, .countdown = &race_countdown_state,
        .count = race_racer_count, .primary = race_primary_racer_index,
        .frontend = (uint8_t)game->frontend.menu_input,
        .repeat = game->frontend.input_latched, .analog = &game->frontend.input_pending,
    };
    ShipRaceMenu session = {
        .input = &input, .text = &menu, .racers = race_racers, .setup = &game->entry,
        .countdown = &race_countdown_state, .records = game->assets.weapons,
        .sound = &game->sound, .spatial = &game->spatial, .primary = race_primary_racer_index,
        .count = race_racer_count, .link = &race_link_enabled, .phase = &race_phase,
        .recording_mode = &race->playback_mode, .level = &race->dim_step,
        .selection = &state->selection, .confirmation = &state->confirmation,
        .fade = &race->fade_value, .options = &state->options,
        .statistics = &state->statistics, .course = &state->course,
        .course_yes = &state->course_yes, .page = &race->menu_page,
        .claimed = &race->quit_claim, .exit_pending = (uint8_t *)&race->exit_pending,
        .music = &state->music, .effects = &state->effects, .track = &state->track,
    };
    const char (*speed_names)[8] = state->speed_names;
    const char (*tracks)[8][64] = state->tracks;
    const uint8_t *cursor = state->cursor;
    ShipPauseMenu choices = {
        .race = &session, .extended = extended, .ships = race_ships,
        .wrecks = race->wrecks, .speed = race->speed_scale,
        .split = race_split_screen, .secondary = race_secondary_racer_index, .remote_primary = race_remote_primary_index,
        .link_status = race_link_mode, .cursor = cursor, .clock = race->timing.clock,
        .shade = game->text_shade, .labels = labels, .counts = counts,
        .initial = &race->pause_initial, .dispatch = &state->action,
        .profile = ship_cheats_profile(game), .challenge = &game->challenge,
        .settings = state->settings,
        .course = state->next_course, .challenge_slot = &state->challenge_slot,
        .challenge_group = &state->challenge_group, .advance_race = &state->advance_race,
        .advance_challenge = &state->advance_challenge, .course_state = &state->course_state,
        .remote_track = &game->challenge_tallies[0x1f], .speed_names = speed_names,
        .tracks = tracks, .teams = state->teams,
        .summary_texture = game->models.texture_base + 2,
    };
    const int32_t mode = race_phase;
    /* The prefilled record name is native: legacy playback and comparisons
     * (no host settings) keep retail's editor, as E runs it. */
    const bool native_name = (game->port_settings.values.flags & LINK_SETTINGS_ENABLED) != 0;
    int16_t *screen = &game->entry.race_menu_state;
    /* The host learns the finish from the previous reply; the results may
     * already be open by the time the recording becomes available. */
    if (race->playback_mode == 1 && !game->race_menu.save_offered &&
        (game->race_menu.save_status & (LINK_RACE_SAVE_READY | LINK_RACE_SAVE_ERROR))) {
        game->race_menu.save_offered = true;
        state->selection = 0;
        *screen = 12;
    }
    const int16_t dispatch = *screen;
    const bool ready = race_split_screen ? race_primary_racer->held_pad_kind && race_secondary_racer->held_pad_kind : race_active_racer->held_pad_kind;
    int32_t next;
    switch (dispatch) {
    case 0:
        if (race->playback_mode == 2 && game->race_menu.save_status) {
            state->selection = 0;
            *screen = 12;
            break;
        }
        /* fall through */
    case 13: /* continue with this race's normal results */
        if ((uint32_t)(mode - 6) >= 2 && race_active_racer->destroyed != 1) *screen = 1;
        else *screen = mode == 6 ? 5 : mode == 7 || mode == 8 ? (int16_t)mode : 1;
        break;
    case 12: {
        if (race->fade_value != -1) break;
        race->dim_step = 8;
        const bool saved = game->race_menu.save_status == LINK_RACE_SAVED;
        const bool replay = race->playback_mode == 2;
        const int rows = 1 + replay + !saved;
        if (ship_menu_input(&input, 0)) state->selection = (state->selection + rows - 1) % rows;
        if (ship_menu_input(&input, 1)) state->selection = (state->selection + 1) % rows;
        if (state->selection >= rows) state->selection = rows - 1;
        for (int i = 0; i < rows; ++i) {
            const char *label = replay && !i ? "WATCH REPLAY AGAIN" : i == rows - 1 ? "CONTINUE" : "SAVE REPLAY";
            ship_text_string(menu.text, (const uint8_t *)label, menu.columns[0], menu.rows[2 + i],
                             state->selection == i ? 18 : 15, menu.link_mode, menu.font_override);
        }
        if (saved || game->race_menu.save_status == LINK_RACE_SAVE_ERROR)
            ship_text_string(menu.text, (const uint8_t *)(saved ? "REPLAY SAVED" : "SAVE FAILED"), menu.columns[0],
                             menu.rows[0], 15, menu.link_mode, menu.font_override);
        if (ship_menu_input(&input, 4)) *screen = 13;
        else if (ship_menu_input(&input, 5) || ship_menu_input(&input, 6)) {
            if (replay && !state->selection) {
                for (int i = 0; i < race_racer_count; ++i)
                    if (ship_racer_type_zero_mode_one(race_racers, i)) race_racers[i].recording.stopped = 0;
                race->fade_value = 0;
                *screen = 3;
            } else if (state->selection == rows - 1) *screen = 13;
            else game->race_menu.save_requested = true;
        }
        break;
    }
    case 1:
        if (race->fade_value != -1) break;
        if (!race_split_screen) race->dim_step = 8;
        if (race_active_racer->held_pad_kind) {
            ShipRaceResult result = {
                .menu = menu, .extended = extended,
                .best_mark = state->best_mark,
                .cursor = cursor, .shade = game->text_shade, .clock = race->timing.clock,
            };
            ship_race_result(&result, &game->entry, race_ships,
                race_racers, race_active_racer, race_primary_racer_index, (uint8_t)race->limits[(int8_t)game->entry.speed_class]);
        }
        if (ship_menu_input(&input, 5)) {
            ship_sound_effect_play(&game->sound, &game->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
            if (!race_split_screen && race_link_mode == 2 &&
                (race_active_racer->destroyed == 1 || race_active_racer->destroyed == 5) &&
                (game->entry.entrant_count >= 3 || mode == 1)) {
                *screen = frontend_code_state.entry.any ? 4 : 9;
                if (native_name) state->name_focus = SHIP_RECORD_CONTINUE;
                else {
                    ship_challenge_encode(&frontend_code_state, (const uint8_t *)game->entry.local_p1_name,
                                          frontend_code_state.flags);
                    if (*screen == 4) ship_text_want(&game->text);
                }
            } else *screen = 2;
        }
        break;
    case 9:
        if (race->fade_value != -1) break;
        if (!race_split_screen) race->dim_step = 8;
        if (race_active_racer->held_pad_kind)
            ship_records_screen(&menu, extended, game->text_shade, &game->entry,
                mode, frontend_code_state.medal_index, speed_names, &player_profile, &game->frontend.notes);
        if (ship_menu_input(&input, 5)) {
            ship_sound_effect_play(&game->sound, &game->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
            *screen = game->frontend.special_reward && frontend_code_state.medal_index ? 11 : 2;
        }
        break;
    case 11:
        if (!state->reward_seen[(uint8_t)game->entry.track_group]) {
            ship_sound_reverb_depth(&game->sound.reverb, 0);
            ship_sound_scene_mute(&game->sound, &game->spatial, (ShipSoundPhase){0, 0});
            ship_sound_update(&game->sound, ship_countdown(race_countdown_state.halt, race_countdown_state.countdown_phase));
            ship_game_reward_movie(game, game->entry.track_group == 0 ? 4 : 3);
            game->frontend.special_reward = 0;
            state->reward_seen[(uint8_t)game->entry.track_group] = 1;
        }
        *screen = 2;
        break;
    case 2:
    case 10:
        if (race->fade_value == -1) {
            if (!state->confirmation) {
                if (!state->course) state->action = ship_menu_choices(&choices, 0);
                else ship_menu_course_confirm(&choices);
            } else ship_menu_restart_confirm(&session, race->timing.clock, cursor);
        }
        ship_menu_action(&session, state->action);
        if (state->confirmation == 1) {
            state->confirmation = 2;
            race->fade_value = 0;
        }
        break;
    case 3:
        if (ship_claim_once(&race->quit_claim)) {
            race_countdown_state.halt = 5;
            race_countdown_state.halt_changed = 1;
            race->playback_mode = 2;
            race_countdown_state.run_on = 0;
            race->exit_pending = 1;
        }
        break;
    case 4: {
        if (race->fade_value != -1 || (native_name && !race_active_racer->held_pad_kind)) break;
        if (!race_split_screen) race->dim_step = 8;
        ShipRecordName name = {
            .menu = &menu, .input = &input, .racers = race_racers,
            .entry = &frontend_code_state, .profile = &player_profile, .cheats = &race_cheat_flags,
            .repeat = &state->name_repeat, .renderer = &game->renderer,
            .sound = &game->sound, .spatial = &game->spatial,
            .setup = &game->entry, .mode = mode, .last_character = 37,
            .alphabet = (const uint8_t *)challenge_alphabet_e,
            .commit_alphabet = (const uint8_t *)challenge_alphabet,
            .alphabet_size = 38, .commit_size = 38,
            .code = race_name_code, .code_context = game,
            .codes = state->codes, .speed_names = speed_names, .text = &game->text,
            .default_name = native_name ? game->entry.local_p1_name : NULL, .focus = state->name_focus,
        };
        if ((race_active_racer->held_pad_kind && ship_record_name(&name, race_primary_racer_index)) ||
            (!native_name && ship_menu_input(&input, 5))) {
            ship_sound_effect_play(&game->sound, &game->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
            *screen = 9;
        }
        state->name_focus = name.focus;
        break;
    }
    case 5:
    case 6:
        if (race->fade_value == -1) {
            if (dispatch == 6 && ship_menu_input(&input, 4)) {
                if (state->page >= 4) state->page -= 4;
                else { state->page = 0; *screen = 5; }
            }
            if (!race_split_screen) race->dim_step = 8;
            /* The dispatch is fixed on entry; back from championship still draws
             * that screen for this field, as retail's switch does. */
            const bool championship = dispatch == 6;
            if (ready) {
                ship_standings_sort(state->standings, state->saved_scores,
                    game->league + (championship ? 0 : 15), race_ships, game->frontend.player_names);
                if (championship)
                    ship_standings_championship(&menu, state->standings, race_racers,
                        race_ships, &game->entry, game->league, race->round,
                        tracks, &player_profile, state->page, state->page + 4);
                else ship_standings_round(&menu, state->standings, race_racers, state->page, state->page + 4);
            }
            if (!championship && ship_menu_input(&input, 4) && state->page > 0) {
                ship_sound_effect_play(&game->sound, &game->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
                state->page = 0;
            }
            if (ship_menu_input(&input, 5) || ship_menu_input(&input, 6)) {
                ship_sound_effect_play(&game->sound, &game->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
                next = state->page + 4;
                if (next < game->entry.entrant_count) state->page = next;
                else if (!championship) { state->page = 0; *screen = 6; }
                else if (ship_menu_input(&input, 5)) {
                    race->fade_value = 0;
                    ship_sound_effect_play(&game->sound, &game->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
                }
            }
        } else if (dispatch == 6 && ship_claim_once(&race->quit_claim)) {
            if (race->round >= game->league[0xa6] - game->league[0xa5]) {
                if (race_link_enabled) {
                    race_countdown_state.halt_changed = 1;
                    race_countdown_state.halt = 9;
                }
                race_countdown_state.exit_timer = 2;
            } else {
                race_countdown_state.halt_changed = 1;
                race_countdown_state.halt = 8;
                race_countdown_state.run_on = 1;
                race_countdown_state.exit_timer = race_link_enabled ? 8 : 3;
            }
            *screen = 0;
            state->page = 0;
        }
        break;
    case 7:
        if (race->fade_value != -1) break;
        if (!race_split_screen) race->dim_step = 8;
        if (race_active_racer->held_pad_kind) {
            ship_standings_sort(state->standings, state->saved_scores, game->challenge_tallies,
                race_ships, game->frontend.player_names);
            ship_standings_list(&menu, state->standings, race_racers, state->page, state->page + 4, 2, 3, 1);
        }
        if (ship_menu_input(&input, 4)) state->page = 0;
        else if (ship_menu_input(&input, 5) || ship_menu_input(&input, 6)) {
            ship_sound_effect_play(&game->sound, &game->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
            next = state->page + 4;
            if (next < game->entry.entrant_count) state->page = next;
            else { state->page = 0; *screen = 2; }
        }
        break;
    case 8:
        if (race->fade_value != -1) break;
        if (!race_split_screen) race->dim_step = 8;
        if (race_active_racer->held_pad_kind)
            ship_challenge_report(&menu, extended, game->text_shade, &game->challenge,
                race_active_racer, game->challenge_scores, &game->frontend.notes);
        if (ship_menu_input(&input, 5)) {
            ship_sound_effect_play(&game->sound, &game->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
            *screen = 2;
        }
        break;
    }
    state->next_course = choices.course;
    game->renderer.packets = (uint8_t *)text.next;
    race->text_index = (uint32_t)(extended->base.next - game->text_packets);
}
