/* Retail 801280c8, 8012850c, 80128cb0, 8012995c, 8012a7d8.
 * Game-code notice: src/game/UPSTREAM_NOTICE. */
#include "pause_menu.h"
#include "bios_libc.h"
#include "challenge_summary.h"
#include "league_standings.h"
#include "race_rules.h"
#include "racer_effects.h"
#include "sound_init.h"
#include "ship_abort.h"
#include <string.h>

enum { PORT_SETTINGS_ACTION = 7, CATEGORY_ACTION = 8 };
enum { CAT_AUDIO, CAT_VIDEO, CAT_GAME, CAT_MISC, CAT_CONTROLS };

void ship_menu_controller(ShipPauseMenu *s, int32_t index)
{
    ShipRaceMenu *r = s->race;
    if ((uint32_t)index >= 15 || r->count > 15) abort();
    Racer *racer = &r->racers[index];
    const ShipMenuText *m = r->text;
    int32_t x = m->columns[0];
    if (racer->destroyed && s->wrecks[index] < 4 &&
        !ship_racers_disabled(r->racers, s->wrecks, r->count)) {
        if (!racer->held_pad_kind) goto idle;
        if (s->link_status == 2) {
            int32_t width = ship_menu_message(m, 0xeb, x, m->rows[2], 15);
            const char *name = index == r->primary ? r->setup->local_p2_name : r->setup->local_p1_name;
            ship_text_string(m->text, (const uint8_t *)name, s->split == 2 ? x : x + width + 12,
                             m->rows[s->split == 2 ? 3 : 2], 15, m->link_mode, m->font_override);
        } else if (s->split == 2) {
            ship_menu_message(m, 0xeb, x, m->rows[2], 15);
            ship_menu_message(m, 0xf3, x, m->rows[3], 15);
            ship_menu_message(m, 0xf4, x, m->rows[4], 15);
        } else ship_menu_message(m, 0xf2, x, m->rows[2], 15);
    }
    if (!racer->held_pad_kind) {
idle:
        if (ship_pause_blocked(r->racers, s->wrecks, r->countdown, *r->recording_mode, index)) {
            ship_menu_message(m, 0xd1, x, m->rows[0], 15);
            ship_text_extended_string(s->extended, s->help, 28, 236, 8, 7, s->shade);
            return;
        }
        racer->missing_pad_timer = (int16_t)(uint16_t)(racer->missing_pad_timer - s->speed);
        if (racer->missing_pad_timer < 0) {
            r->countdown->halt_changed = 1;
            r->countdown->halt = 1;
            r->countdown->pause_owner = (uint8_t)index;
            r->countdown->run_on = 1;
            racer->missing_pad_timer = 0;
        }
    } else {
        racer->missing_pad_timer = 2;
        if (*r->recording_mode != 2 && (uint32_t)s->ships[index].timer - 151u < 129u) {
            const char *name = index == r->primary ? r->setup->local_p1_name :
                               index == s->secondary ? r->setup->local_p2_name :
                               index == s->remote_primary ? r->setup->remote_p1_name : r->setup->remote_p2_name;
            ship_text_string(m->text, (const uint8_t *)name, x, m->rows[1], 15,
                             m->link_mode, m->font_override);
        }
    }
}

void ship_menu_options(ShipPauseMenu *s)
{
    ShipRaceMenu *r = s->race;
    const ShipMenuText *m = r->text;
    static const int32_t labels[4] = {0x94, 0x95, 0x41, 0xdb};
    const int target = s->touch ? ship_menu_tapped_row(r->input->tap, SHIP_MENU_PAUSE_AUDIO) : -1;
    if (target >= 0 && target < 4) *s->option = target;
    int32_t row = 1;
    for (int32_t i = 0; i < 4; ++i) {
        ship_menu_message(m, labels[i], m->columns[0], m->rows[++row], i == *s->option && i != 2 ? 18 : 15);
        if (s->touch)
            ship_menu_target(SHIP_MENU_PAUSE_AUDIO, i, m->columns[0], m->rows[row], 432 - m->columns[0],
                             m->rows[row + 1] - m->rows[row]);
        if (i == 2) row += 2;
    }
    const int32_t last = 3;
    char text[16];
    int32_t level = r->setup->music_volume / 10;
    if (level > 10) level = 10;
    ship_bios_sprintf(text, "[%.2d]", level);
    ship_text_string(m->text, (const uint8_t *)text, 400, m->rows[2], *s->option == 0 ? 18 : 15,
                     m->link_mode, m->font_override);
    r->setup->music_volume = (int16_t)(level * 10);
    level = r->setup->sfx_volume / 10;
    if (level > 10) level = 10;
    ship_bios_sprintf(text, "[%.2d]", level);
    ship_text_string(m->text, (const uint8_t *)text, 400, m->rows[3], *s->option == 1 ? 18 : 15,
                     m->link_mode, m->font_override);
    r->setup->sfx_volume = (int16_t)(level * 10);
    if (r->setup->music_selection > s->track_count) r->setup->music_selection = 1;
    const unsigned track = s->music_extended && *s->music_extended ? *s->music_extended : r->setup->music_selection;
    char label[48];
    int32_t mode = *s->option == 2 ? 18 : 15;
    s->music_label(s->music_data, track, SHIP_MUSIC_FOLDER, label, 20);
    if (label[0])
        ship_text_string(m->text, (const uint8_t *)label, 280, m->rows[4],
                         mode, m->link_mode, m->font_override);
    for (ShipMusicLabel kind = SHIP_MUSIC_TITLE; kind <= SHIP_MUSIC_ARTIST; ++kind) {
        s->music_label(s->music_data, track, kind, label, sizeof label);
        ship_text_string(m->text, (const uint8_t *)label, m->columns[0], m->rows[5 + kind],
                         mode, m->link_mode, m->font_override);
    }
    if (ship_menu_input(r->input, 0)) {
        ship_sound_effect_play(r->sound, r->spatial, 22, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
        if (--*s->option < 0) *s->option = last;
    }
    if (ship_menu_input(r->input, 1)) {
        ship_sound_effect_play(r->sound, r->spatial, 22, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
        if (++*s->option > last) *s->option = 0;
    }
    switch (*s->option) {
    case 0:
        if (ship_menu_input(r->input, 2) && r->setup->music_volume > 0) {
            ship_sound_effect_play(r->sound, r->spatial, 6, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
            r->setup->music_volume -= 10;
        }
        if (ship_menu_input(r->input, 3) && r->setup->music_volume < 100) {
            ship_sound_effect_play(r->sound, r->spatial, 6, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
            r->setup->music_volume += 10;
        }
        if (r->setup->music_volume < 0) r->setup->music_volume = 0;
        if (r->setup->music_volume > 100) r->setup->music_volume = 100;
        break;
    case 1:
        if (ship_menu_input(r->input, 2)) {
            ship_sound_effect_play(r->sound, r->spatial, 6, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
            r->setup->sfx_volume -= 10;
        }
        if (ship_menu_input(r->input, 3)) {
            ship_sound_effect_play(r->sound, r->spatial, 6, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
            r->setup->sfx_volume += 10;
        }
        if (r->setup->sfx_volume < 0) r->setup->sfx_volume = 0;
        if (r->setup->sfx_volume > 100) r->setup->sfx_volume = 100;
        break;
    case 2:
        if (s->music_choose(s->music_data, r->input))
            ship_sound_effect_play(r->sound, r->spatial, 6, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
        break;
    }
    if (ship_menu_input(r->input, 4)) {
        ship_sound_effect_play(r->sound, r->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
        *r->options = 0;
        r->setup->music_volume = *r->music;
        r->setup->sfx_volume = *r->effects;
        r->setup->music_selection = *r->track;
        *s->music_folder = s->saved_music_folder;
        if (s->music_extended) *s->music_extended = s->saved_music_extended;
    }
    ship_sound_cd_volume(r->sound, (uint8_t)(r->setup->music_volume * 255 / 100));
    ship_sound_master_volume(r->sound, (uint8_t)r->setup->sfx_volume, (uint8_t)r->setup->sfx_volume);
    if ((target == 3 || ship_menu_input(r->input, 5) || ship_menu_input(r->input, 6)) && *s->option == 3) {
        ship_sound_effect_play(r->sound, r->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
        *r->options = 0; *r->page = 0;
    }
}

static int32_t menu_choices(ShipPauseMenu *s, int32_t menu)
{
    ShipRaceMenu *r = s->race;
    if ((uint32_t)menu >= 3) abort();
    int32_t labels[3][6], counts[3];
    memcpy(labels, s->labels, sizeof labels); memcpy(counts, s->counts, sizeof counts);
    *r->level = 8; s->course.mode = (int8_t)r->setup->speed_class;
    bool enabled = false;
    if (r->setup->track_group < 2) {
        if (s->link_status != 2) enabled = true;
        else if (s->split) {
            if (*r->phase != 6) {
                ship_next_course(s->profile, r->setup, 1, &s->course);
                *r->level = s->course.page; enabled = true;
            }
        } else if (*r->phase == 0 && ship_next_course(s->profile, r->setup, 0, &s->course)) {
            *r->level = s->course.page; enabled = true;
        } else if (*r->phase == 8) {
            enabled = ship_challenge_next_slot(s->profile, r->setup->track_group, s->challenge,
                                                s->challenge_slot, s->challenge_group);
        } else goto adjust;
    }
    if (*r->phase == 8) {
        labels[0][3] = 282; labels[0][0] = 284; labels[1][2] = 284;
        labels[2][3] = 282; labels[1][5] = 282;
    } else {
adjust:
        if (*r->phase == 0 || *r->phase == 7) { labels[0][0] = 283; labels[1][2] = 283; }
    }
    if (!enabled) for (unsigned i = 0; i < 3; ++i) --counts[i];
    if (*r->phase == 1) for (unsigned i = 0; i < 3; ++i) --counts[i];
    else if ((uint32_t)(*r->phase - 7) >= 2) { labels[1][4] = 281; --counts[1]; }
    if (*s->initial && enabled) { *s->initial = 0; *r->page = menu == 0 ? 3 : 0; }
    if (*r->phase == 7) labels[1][4] = 217;
    if (menu == 0 && (s->link_status != 2 || r->racers[r->primary].recording.stopped ||
        (s->secondary != -1 && r->racers[s->secondary].recording.stopped))) {
        labels[0][2] = 281;
        if (*r->page == counts[0] - 1) *r->page = counts[0] - 2;
        --counts[0];
    }
    if (counts[menu] < 0 || counts[menu] > 6) abort();
    const bool categories = menu == 1 && s->port_settings && (s->port_settings->values.flags & LINK_SETTINGS_CATEGORIES);
    const uint32_t inputs = categories ? s->port_settings->values.input_devices : 0;
    const bool wii = categories && s->port_settings->wii.present;
    const int32_t category_rows = CAT_CONTROLS + (wii || (inputs & LINK_INPUT_ACTION_MENU));
    static const uint8_t orders[][CAT_CONTROLS + 1] = {
        {CAT_AUDIO, CAT_VIDEO, CAT_GAME, CAT_MISC, CAT_CONTROLS},
        {CAT_AUDIO, CAT_VIDEO, CAT_CONTROLS, CAT_GAME, CAT_MISC},
    };
    const uint8_t *order = orders[wii || (inputs & LINK_INPUT_CONTROL_SETUP)];
    int32_t port_row = -1;
    if (categories) {
        counts[1] += category_rows - 1;
    } else if (menu == 1 && s->port_settings) {
        port_row = counts[1] < 3 ? counts[1] : 3; /* before Exit Game in older recordings */
        ++counts[1];
    }
    const int32_t hidden_restart = categories ? 2 + category_rows - 1 : 2;
    const unsigned view = SHIP_MENU_PAUSE + menu;
    const int target = s->touch ? ship_menu_tapped_row(r->input->tap, view) : -1;
    if (target >= 0 && target < counts[menu] && !(*r->phase == 6 && target == hidden_restart)) {
        *r->page = target;
        r->input->touch_confirm = 6;
    }
    if (ship_menu_input(r->input, 0)) {
        ship_sound_effect_play(r->sound, r->spatial, 22, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
        if (--*r->page < 0) *r->page = counts[menu] - 1;
        if (*r->phase == 6 && menu == 1 && *r->page == hidden_restart) --*r->page;
    }
    if (ship_menu_input(r->input, 1)) {
        ship_sound_effect_play(r->sound, r->spatial, 22, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
        if (++*r->page == counts[menu]) *r->page = 0;
        if (*r->phase == 6 && menu == 1 && *r->page == hidden_restart) ++*r->page;
    }
    if (categories && (s->port_settings->values.flags & LINK_SETTINGS_FAST_MENU) &&
        *r->page >= 1 && *r->page <= category_rows &&
        (ship_menu_input(r->input, 5) || ship_menu_input(r->input, 6)))
        return CATEGORY_ACTION + order[*r->page - 1];
    const ShipMenuText *m = r->text;
    int32_t row = 2;
    for (int32_t i = 0; i < counts[menu]; ++i) {
        if (*r->phase == 6 && i == hidden_restart) continue;
        const int32_t line = *r->phase == 6 ? row++ : row + i;
        const int32_t y = m->rows[line];
        if (s->touch)
            ship_menu_target(view, i, m->columns[0], y, 432 - m->columns[0], m->rows[line + 1] - y);
        const int32_t mode = *r->page == i ? 18 : 15;
        if (categories && i >= 1 && i <= category_rows) {
            const unsigned category = order[i - 1];
            static const uint16_t setup_messages[] = {118, 119, 116};
            if (category <= CAT_GAME)
                ship_menu_message(m, setup_messages[category], m->columns[0], y, mode);
            else {
                const char *title = category == CAT_MISC ? SHIP_SETTINGS_MISC_TITLE : ship_settings_controls_title(s->port_settings);
                ship_text_string(m->text, (const uint8_t *)title, m->columns[0], y, mode, m->link_mode, m->font_override);
            }
        } else if (i == port_row)
            ship_text_string(m->text, (const uint8_t *)SHIP_PORT_SETTINGS_TITLE, m->columns[0], y,
                             mode, m->link_mode, m->font_override);
        else {
            const int32_t source = i - (categories && i > category_rows ? category_rows - 1 : i > port_row && port_row >= 0);
            ship_menu_message(m, labels[menu][source], m->columns[0], y, mode);
        }
    }
    if (categories && *r->page >= 1 && *r->page <= category_rows) return CATEGORY_ACTION + order[*r->page - 1];
    if (port_row >= 0 && *r->page == port_row) return PORT_SETTINGS_ACTION;
    int32_t result = 6;
    if (menu == 0) switch (*r->page) {
    case 0: result = 1; break; case 1: result = 2; break;
    case 2: result = labels[0][2] == 281 ? 6 : 4; break;
    }
    else if (menu == 1) switch (*r->page - (categories && *r->page > category_rows ? category_rows - 1 :
                                         port_row >= 0 && *r->page > port_row)) {
    case 0: result = 0; break; case 1: result = 3; break; case 2: result = 1; break;
    case 3: result = 2; break; case 4: result = labels[1][4] == 281 ? 6 : 5; break;
    }
    else switch (*r->page) { case 0: result = 0; break; case 1: result = 1; break; case 2: result = 2; break; }
    return result;
}

/* The playing track sits above the help line; the rows rise to make room. */
enum { PLAYING_RISE = 18, PLAYING_Y = 222 };
int32_t ship_menu_choices(ShipPauseMenu *s, int32_t menu)
{
    if (!s->playing || !*s->playing) return menu_choices(s, menu);
    ShipRaceMenu *r = s->race;
    ShipMenuText *text = r->text, raised = *text;
    int32_t rows[16];
    for (unsigned i = 0; i < 16; ++i) rows[i] = text->rows[i] - PLAYING_RISE;
    raised.rows = rows;
    r->text = &raised;
    const int32_t result = menu_choices(s, menu);
    r->text = text;
    ship_text_side_marquee(s->extended, (const uint8_t *)s->playing, 28, 490, PLAYING_Y, 7, s->shade,
                           s->playing_fields);
    return result;
}

static void challenge_settings(ChallengeResult *result, const ChallengeSettings *settings)
{
    result->track = settings->track; result->speed_class = settings->speed_class;
    result->player_ship = settings->player_ship; result->laps = settings->laps;
    result->count = settings->count;
    for (unsigned i = 0; i < 3; ++i) {
        result->score[i] = settings->score[i]; result->place[i] = settings->place[i];
        result->time[i] = (uint16_t)(settings->time[i] * 100);
    }
}

void ship_menu_course_confirm(ShipPauseMenu *s)
{
    ShipRaceMenu *r = s->race;
    const ShipMenuText *m = r->text;
    *r->level = 8;
    for (int16_t direction = 0; direction < 2; ++direction) if (ship_menu_input(r->input, direction)) {
        ship_sound_effect_play(r->sound, r->spatial, 22, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
        *r->course_yes = (int32_t)((uint32_t)*r->course_yes + 1) & 1;
    }
    int32_t y = 0;
    if (*r->phase == 0 || *r->phase == 7) {
        char text[40];
        ship_menu_message(m, s->course.mode + 0x63, m->columns[0], m->rows[2], 15);
        if ((uint8_t)r->setup->track_group >= 4 || (uint16_t)s->course.slot >= 8) abort();
        const char *name = s->tracks[(uint8_t)r->setup->track_group][s->course.slot];
        if (!memchr(name, 0, 40)) abort();
        ship_bios_sprintf(text, "%s", name);
        ship_text_string(m->text, (const uint8_t *)text, m->columns[0], m->rows[3], 15,
                         m->link_mode, m->font_override);
        y = m->rows[4];
    } else if (*r->phase == 8) {
        if ((uint8_t)r->setup->track_group >= 2 || s->challenge->kind >= 4 ||
            (uint16_t)*s->challenge_slot >= 8 || s->challenge->slot >= 8) abort();
        uint8_t saved = s->challenge->slot;
        const ChallengeSettings *settings = &s->settings[(uint8_t)r->setup->track_group][s->challenge->kind][*s->challenge_slot];
        challenge_settings(s->challenge, settings);
        y = ship_challenge_summary(m, s->extended, 0, s->challenge, r->setup,
                                   s->summary_texture, s->speed_names, s->tracks, s->teams);
        settings = &s->settings[(uint8_t)r->setup->track_group][s->challenge->kind][saved];
        challenge_settings(s->challenge, settings);
    }
    const int target = s->touch ? ship_menu_tapped_row(r->input->tap, SHIP_MENU_PAUSE_COURSE) : -1;
    if (target >= 0 && target <= 1) *r->course_yes = target;
    if (s->touch) {
        ship_menu_target(SHIP_MENU_PAUSE_COURSE, 0, m->columns[0], y, 140, 18);
        ship_menu_target(SHIP_MENU_PAUSE_COURSE, 1, m->columns[0], y + 18, 140, 18);
    }
    ship_menu_message(m, 0xd0, m->columns[0] + 22, y, *r->course_yes ? 15 : 18);
    ship_menu_message(m, 0xcf, m->columns[0] + 22, y + 18, *r->course_yes ? 18 : 15);
    if ((s->clock & 63) >= 33)
        ship_text_string(m->text, s->cursor, m->columns[0], y + (*r->course_yes ? 18 : 0), 18,
                         m->link_mode, m->font_override);
    if (ship_menu_input(r->input, 4)) {
        ship_sound_effect_play(r->sound, r->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
        *r->course = 0;
        for (unsigned i = 0; i < r->count; ++i) r->racers[i].pressed_pad_buttons = 0;
    }
    if ((target >= 0 && target <= 1) || ship_menu_input(r->input, 5) || ship_menu_input(r->input, 6)) {
        ship_sound_effect_play(r->sound, r->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
        if (!*r->course_yes) *r->course = 0;
        else if (*r->phase == 0 || *r->phase == 7) {
            *s->advance_race = 1; *r->course = 2;
            *s->remote_track = (uint8_t)(ship_challenge_track(s->course.slot, r->setup->track_group) + 1);
            *s->course_state = 0;
        } else if (*r->phase == 8) {
            *s->advance_challenge = 1; *r->course = 2;
            s->challenge->kind = (uint8_t)*s->challenge_group; s->challenge->slot = (uint8_t)*s->challenge_slot;
        }
        for (unsigned i = 0; i < r->count; ++i) r->racers[i].pressed_pad_buttons = 0;
        *r->course_yes = 0; *r->page = 0;
    }
}

void ship_menu_pause(ShipPauseMenu *s)
{
    ShipRaceMenu *r = s->race;
    if (*r->fade == -1) ship_text_extended_string(s->extended, s->help, 28, 236, 8, 7, s->shade);
    int32_t paused = (int8_t)r->countdown->pause_owner;
    if (r->countdown->halt == 1 &&
        ship_racer_type_zero_mode_one(r->racers, paused) && !r->racers[paused].held_pad_kind) {
        ++*s->controller_frames;
        if (*s->controller_frames >= 3)
            ship_menu_message(r->text, 209, r->text->columns[0], r->text->rows[0], 15);
        return;
    }
    *s->controller_frames = 0;
    if (*r->recording_mode == 3) {
        if ((uint32_t)r->primary >= 15 || !s->autopilot) abort();
        *r->recording_mode = 1;
        Ship *ship = &s->ships[r->primary];
        ship->handler = s->autopilot; ship->timer = 0; ship->flags = 0; ship->autopilot_time_left = 0;
        return;
    }
    if (*r->options) { *r->level = 8; ship_menu_options(s); return; }
    if (s->port_settings && (s->port_settings->values.flags & LINK_SETTINGS_MENU_BACK) &&
        r->countdown->halt == 1 && *r->fade == -1 && !*r->confirmation && !*r->course && !*r->statistics &&
        ship_racer_type_zero_mode_one(r->racers, paused) && ship_menu_input(r->input, 4)) {
        ship_menu_action(r, SHIP_MENU_BACK_TO_RACE);
        return;
    }
    if (*r->recording_mode == 2 && ship_racer_type_zero_mode_one(r->racers, paused)) {
        if (*r->fade == -1) {
            if (*r->confirmation) ship_menu_restart_confirm(r, s->clock, s->cursor);
            else if (*r->course) ship_menu_course_confirm(s);
            else *s->dispatch = ship_menu_choices(s, 2);
        }
        ship_menu_action(r, *s->dispatch); return;
    }
    if (!*r->statistics) {
        if (*r->fade == -1) {
            if (ship_racer_type_zero_mode_one(r->racers, paused)) {
                if (*r->confirmation) ship_menu_restart_confirm(r, s->clock, s->cursor);
                else if (*r->course) ship_menu_course_confirm(s);
                else {
                    *s->dispatch = ship_menu_choices(s, 1);
                    if (*s->dispatch >= PORT_SETTINGS_ACTION) {
                        if (ship_menu_input(r->input, 5) || ship_menu_input(r->input, 6)) {
                            ship_sound_effect_play(r->sound, r->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
                            s->port_settings->page = *s->dispatch == PORT_SETTINGS_ACTION ? SHIP_SETTINGS_LEGACY :
                                *s->dispatch == CATEGORY_ACTION + CAT_CONTROLS ? SHIP_SETTINGS_CONTROLLERS :
                                (ShipSettingsPage)(SHIP_SETTINGS_AUDIO + *s->dispatch - CATEGORY_ACTION);
                            s->port_settings->open = true;
                            s->port_settings->row = s->port_settings->game_row = 0;
                            if (s->port_settings->values.video_preset) s->port_settings->video_row = 0;
                        }
                        return;
                    }
                }
            } else {
                *r->level = 8;
                ship_text_extended_string(s->extended, r->text->messages[267], r->text->columns[0] + 22,
                                          r->text->rows[0], 16, 0, s->shade);
            }
        }
        ship_menu_action(r, *s->dispatch); return;
    }
    *r->level = 8;
    if (*r->phase == 8) {
        ship_challenge_summary(r->text, s->extended, 0, s->challenge, r->setup,
                                s->summary_texture, s->speed_names, s->tracks, s->teams);
        if (ship_menu_input(r->input, 5) || ship_menu_input(r->input, 4) || ship_menu_input(r->input, 6)) {
            ship_sound_effect_play(r->sound, r->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
            *r->statistics = 0;
        }
    } else {
        ship_standings_sort(s->standings, s->saved_scores, s->scores, s->ships, s->pilot_names);
        ship_standings_list(r->text, s->standings, r->racers, *s->statistics_page, *s->statistics_page + 4, 2, 3, 1);
        if (ship_menu_input(r->input, 5) || ship_menu_input(r->input, 6)) {
            ship_sound_effect_play(r->sound, r->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
            int32_t page = *s->statistics_page + 4;
            if (page < r->setup->entrant_count) *s->statistics_page = page;
            else { *s->statistics_page = 0; *r->statistics = 0; *r->page = 0; }
        }
        if (ship_menu_input(r->input, 4)) {
            if (*s->statistics_page > 0) { *s->statistics_page = 0; return; }
            ship_sound_effect_play(r->sound, r->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
            *s->statistics_page = 0; *r->statistics = 0;
        }
    }
}
