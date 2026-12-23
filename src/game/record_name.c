/* Retail 80100f10 with its in-race 801006e4/80100094 paths, recovered from
 * ag3-decomp 8cbb764f69a57a520f19d758fb93ccba88a0ca74.
 * Game-code notice: src/game/UPSTREAM_NOTICE. */
#include "record_name.h"
#include "bios_libc.h"
#include "effects.h"
#include "scene_overlay.h"
#include "sound_effects.h"
#include "progression.h"
#include "racer_state.h"
#include "ship_abort.h"
#include <string.h>

extern const char format_name[], format_triple[], end_marker[];
extern const char medal_labels[4][32];
extern const char cheat_msg_alltrack[], cheat_msg_proto[], cheat_msg_phantom[];
extern const char cheat_msg_alltnt[], cheat_msg_allcng[], cheat_msg_nofear[];
extern const char cheat_msg_nopain[], cheat_msg_unlimit[], cheat_msg_collide[];
extern const char cheat_msg_mirror[], cheat_msg_crafts[], cheat_msg_axcel[];

static uint8_t character(const uint8_t *alphabet, size_t size, int32_t index)
{
    if (index < 0 || (size_t)index >= size) abort();
    return alphabet[index];
}

static int32_t delete_index(const ShipRecordName *s)
{
    for (int32_t i = 0; i <= s->last_character; ++i)
        if (character(s->alphabet, s->alphabet_size, i) == 100) return i;
    return 0;
}

uint32_t ship_cheat_codes(const uint8_t code[9], const uint8_t *const codes[15],
                          RaceFlags *flags, PlayerProfile *p)
{
    static const char *const messages[13] = {
        cheat_msg_alltrack, cheat_msg_proto, cheat_msg_phantom, cheat_msg_alltnt,
        cheat_msg_allcng, cheat_msg_nofear, cheat_msg_nopain, cheat_msg_unlimit,
        cheat_msg_collide, NULL, cheat_msg_mirror, cheat_msg_crafts, cheat_msg_axcel
    };
    uint32_t matched = 0;
    for (unsigned i = 0; i < 15; ++i) {
        bool match = true;
        for (unsigned j = 0; j < 9 && codes[i][j]; ++j)
            if (code[j] != codes[i][j]) match = false;
        if (!match) continue;
        switch (i) {
        case 0: case 1: case 2: case 3: case 4: flags->unlock_cheats[i + 1] = 1; break;
        case 5: flags->shield_gate ^= 1; break;
        case 6: flags->zero_gate ^= 1; break;
        case 7: flags->unlimited_pickups ^= 1; break;
        case 8: flags->collision_cheat ^= 1; break;
        case 9: flags->unlock_cheats[0] = 1; break;
        case 10: flags->mirror_and_craft_cheats[0] = 1; break;
        case 11: flags->mirror_and_craft_cheats[1] ^= 1; break;
        case 12: flags->boosted_handling ^= 1; break;
        case 13: break; /* Its movie action requires frontend player -1. */
        case 14: flags->height_gate ^= 1; break;
        }
        if (i < 13 && messages[i]) ship_bios_printf(stdout, messages[i]);
        matched |= 1u << i;
    }
    ship_cheat_unlocks(flags, p);
    return matched;
}

void ship_cheat_unlocks(const RaceFlags *flags, PlayerProfile *p)
{
    if (flags->unlock_cheats[1])
        for (unsigned j = 0; j < 22; ++j)
            for (unsigned m = 0; m < 4; ++m) p->unlocks.rows[m].tracks[j] = 1;
    if (flags->unlock_cheats[2])
        for (int32_t j = 0; j < 6; ++j)
            for (unsigned m = 0; m < 4; ++m)
                p->unlocks.rows[m].tracks[ship_challenge_track(j, 2)] = 1;
    if (flags->unlock_cheats[3])
        for (unsigned j = 0; j < 2; ++j) p->unlocks.rows[3].modes[j] = 1;
    if (flags->unlock_cheats[4])
        for (unsigned k = 0; k < 2; ++k)
            for (unsigned j = 0; j < 4; ++j) p->trial_unlocks[k][j][0] = 1;
    if (flags->unlock_cheats[5]) {
        for (unsigned k = 0; k < 2; ++k)
            for (unsigned j = 0; j < 8; ++j) {
                p->challenge_unlocks[k][0][j] = 1; p->challenge_unlocks[k][2][j] = 1;
                p->challenge_unlocks[k][1][j] = 1; p->challenge_unlocks[k][3][j] = 1;
            }
        p->challenge_unlocks[0][2][8] = 1; p->challenge_unlocks[1][2][8] = 1;
    }
    if (flags->mirror_and_craft_cheats[0])
        for (unsigned k = 0; k < 2; ++k)
            for (unsigned j = 0; j < 8; ++j)
                for (unsigned m = 0; m < 4; ++m) p->unlocks.rows[m].groups[k][j] = 1;
}

/* 80100094: each matched code flashes the screen white. Player -1 is the
 * frontend's, whose menu draws the flash in average blending. */
static void apply_code(ShipRecordName *s, int32_t player)
{
    uint8_t code[9];
    for (unsigned i = 0; i < 9; ++i)
        code[i] = character(s->commit_alphabet, s->commit_size, s->entry->flags[i]);
    code[8] = 0;
    const uint32_t codes = s->code ? s->code(s->code_context, code, s->codes) :
                                     ship_cheat_codes(code, s->codes, s->cheats, s->profile);
    s->movie_cheat = player == -1 && (codes & SHIP_CHEAT_MOVIES);
    for (uint32_t matched = s->movie_cheat ? codes & ~SHIP_CHEAT_MOVIES : codes;
         matched; matched &= matched - 1) {
        const int16_t xy[4][2] = {{0, 0}, {512, 0}, {0, 256}, {512, 256}};
        /* Text and flash packets share the original allocation stream. */
        s->renderer->packets = (uint8_t *)s->menu->text->next;
        POLY_F4 *flash = ship_effect_flat_quad(s->renderer, xy, (CVECTOR){255, 255, 255, 0}, 1);
        ship_renderer_link(s->menu->text->head, flash);
        if (player == -1) {
            DR_MODE *mode = (void *)s->renderer->packets;
            s->renderer->packets += sizeof *mode;
            SetDrawMode(mode, 1, 1, GetTPage(0, 0, 0, 0), NULL);
            ship_renderer_link(s->menu->text->head, mode);
        }
        ship_overlay_flat(xy, (CVECTOR){255, 255, 255, 0}, 0, true);
        s->menu->text->next = (POLY_FT4 *)s->renderer->packets;
    }
}

static void finish(ShipRecordName *s, int32_t player)
{
    CodeState *c = s->entry;
    uint8_t *name = (uint8_t *)c;
    name[c->character_count] = 0; c->alphabet_index = 0; c->confirm_selected = 0;
    for (unsigned i = 0; i < 9; ++i) c->flags[i] = c->edit_indices[i];
    apply_code(s, player);
    c->character_count = 0;
}

/* Keyboard entry, in the carousel's own terms: a typed character is the one
 * confirm would add, Backspace is its Erase, Enter its End. */
static bool typed(ShipRecordName *s, int32_t player)
{
    CodeState *c = s->entry;
    uint8_t *name = (uint8_t *)c;
    for (unsigned key; (key = ship_text_take(s->text)); ) {
        if (key == SHIP_TEXT_ENTER) {
            finish(s, player);
            return true;
        }
        if (key == SHIP_TEXT_BACKSPACE) {
            if (c->character_count <= 0) continue;
            name[--c->character_count] = 0;
            c->alphabet_index = delete_index(s);
            c->confirm_selected = 0;
        } else {
            const int32_t index = ship_text_index(key, s->alphabet, s->last_character);
            if (index < 0 || c->character_count >= 8) continue;
            name[c->character_count++] = (uint8_t)index;
            if (c->character_count < 8) c->alphabet_index = c->flags[c->character_count];
            else if (s->default_name) c->alphabet_index = delete_index(s);
            else c->confirm_selected = 1;
        }
        ship_sound_effect_play(s->sound, s->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
    }
    return false;
}

int32_t ship_name_edit(ShipRecordName *s, const Racer *racer, int32_t player, const ShipNameField *f)
{
    CodeState *c = s->entry;
    uint8_t *name = (uint8_t *)c;
    const ShipMenuText *menu = s->menu;
    int32_t x = f->x;
    const int32_t y = f->y;
    bool left = (racer->held_pad_buttons & 0x80) != 0, right = (racer->held_pad_buttons & 0x20) != 0;
    const uint8_t *pad = racer->pad_sample;
    if ((pad[0] | (uint16_t)pad[1] << 8) == 0x7300) {
        int32_t axis = pad[6] - 128;
        if (axis >= 93) right = true;
        else if (axis <= -93) left = true;
    }
    s->repeat->cursor = (int32_t)((uint32_t)s->repeat->cursor + 1);
    if (f->prompt_y) {
        if (f->scene == 12 || f->scene == 13)
            ship_text_extended_string(s->prompt, menu->messages[123], x, f->prompt_y, 8,
                                      c->confirm_selected ? 6 : 8, s->shade);
        else ship_menu_message(menu, 123, x, f->prompt_y, c->confirm_selected ? f->prompt_color : f->scene);
    }
    const int32_t color = c->confirm_selected ? f->selected_color : f->color;
    for (int32_t i = 0; i < c->character_count; ++i) {
        uint8_t ch = character(s->alphabet, s->alphabet_size, name[i]);
        int32_t advance = ship_text_character(menu->text, ch, x, y, color);
        x = (int32_t)((uint32_t)x + (uint32_t)advance);
    }
    if ((c->character_count < 8 || s->default_name) && !c->confirm_selected &&
        (((s->repeat->cursor & 7) < 3 && !left && !right) || left || right)) {
        uint8_t ch = character(s->alphabet, s->alphabet_size, c->alphabet_index);
        if (ch == 101)
            ship_text_string(menu->text, (const uint8_t *)end_marker, x, y, f->color,
                             menu->link_mode, menu->font_override);
        else ship_text_character(menu->text, ch == 100 ? '#' : ch == 32 ? '_' : ch, x, y, f->color);
    }
    if (right) {
        ship_code_flags_set(c);
        if (c->character_count == 8) c->alphabet_index = delete_index(s);
        else {
            int32_t repeat = s->repeat->right = (int32_t)((uint32_t)s->repeat->right + 1);
            if (repeat == -9 || (repeat > 0 && repeat % 3 == 0)) {
                if (!c->confirm_selected) ship_sound_effect_play(s->sound, s->spatial, 6, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
                c->alphabet_index = (int32_t)((uint32_t)c->alphabet_index + 1);
                if (c->alphabet_index > s->last_character) c->alphabet_index = 0;
            }
        }
    } else s->repeat->right = -10;
    if (left) {
        ship_code_flags_set(c);
        if (c->character_count == 8) c->alphabet_index = delete_index(s);
        else {
            int32_t repeat = s->repeat->left = (int32_t)((uint32_t)s->repeat->left + 1);
            if (repeat == -9 || (repeat > 0 && repeat % 3 == 0)) {
                if (!c->confirm_selected) ship_sound_effect_play(s->sound, s->spatial, 6, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
                c->alphabet_index = (int32_t)((uint32_t)c->alphabet_index - 1);
                if (c->alphabet_index < 0) c->alphabet_index = s->last_character;
            }
        }
    } else s->repeat->left = -10;
    if (ship_menu_input(s->input, 5)) {
        if (c->confirm_selected || character(s->alphabet, s->alphabet_size, c->alphabet_index) == 101) {
            finish(s, player);
            return 1;
        }
        ship_sound_effect_play(s->sound, s->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
        if (character(s->alphabet, s->alphabet_size, c->alphabet_index) == 100) {
            if (c->character_count > 0) {
                name[--c->character_count] = 0; c->alphabet_index = delete_index(s);
            }
        } else {
            name[c->character_count++] = (uint8_t)c->alphabet_index;
            if (c->character_count < 8) c->alphabet_index = c->flags[c->character_count];
            else if (s->default_name) c->alphabet_index = delete_index(s);
            else c->confirm_selected = 1;
        }
        ship_racer_clear_pressed(s->racers, s->input->count);
    }
    if (s->text && (!s->default_name || (s->focus == SHIP_RECORD_EDIT && !c->confirm_selected)) &&
        typed(s, player)) return 1;
    if (f->prompt_y) {
        if (ship_menu_input(s->input, 4) && f->allow_cancel) {
            c->confirm_selected = 0;
            return 2;
        }
        if (ship_menu_input(s->input, 1) && !c->confirm_selected) {
            ship_sound_effect_play(s->sound, s->spatial, 22, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
            c->confirm_selected = 1;
        }
        if (ship_menu_input(s->input, 0) && c->confirm_selected) {
            ship_sound_effect_play(s->sound, s->spatial, 22, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
            if (!s->default_name && c->confirm_selected == 1 && c->character_count == 8) c->character_count = 7;
            c->confirm_selected = 0;
        }
    }
    return 0;
}

bool ship_record_name(ShipRecordName *s, int32_t player)
{
    if ((uint32_t)player >= 15 || s->input->count > 15 ||
        (uint32_t)s->entry->character_count >= offsetof(CodeState, alphabet_index) || s->last_character < 0 ||
        s->last_character == INT32_MAX || (size_t)s->last_character >= s->alphabet_size) abort();
    const int32_t speed = (int8_t)s->setup->speed_class, track = s->setup->track_id - 1, split = s->mode == 1;
    if (speed < 0 || speed > 3 || track < 0 || track > 21 ||
        !memchr(s->speed_names[speed], 0, 8)) abort();
    const ShipMenuText *menu = s->menu;
    CodeState *c = s->entry;
    char text[8 + 32 + 64 + 3];
    if (c->medal_index && s->mode != 1) {
        if (c->medal_index > 3 || !memchr(menu->messages[278], 0, 64)) abort();
        ship_bios_sprintf(text, format_triple, s->speed_names[speed], medal_labels[c->medal_index], menu->messages[278]);
    } else ship_bios_sprintf(text, format_name, s->speed_names[speed]);
    if (strlen(text) >= 64) abort();
    const int32_t x = menu->columns[0];
    ship_text_string(menu->text, (const uint8_t *)text, x, menu->rows[1], 15, menu->link_mode, menu->font_override);
    int32_t row = 3;
    if (c->entry.pending[1]) {
        ship_menu_message(menu, 0x104, x, menu->rows[3], 15);
        row = 5;
        ship_text_race_time(menu->text, (int32_t)s->profile->records[split][track][0][speed].time,
                            x, menu->rows[4], 18, 18, menu->link_mode);
    }
    if (c->entry.pending[0]) {
        ship_menu_message(menu, 0x103, x, menu->rows[row++], 15);
        ship_text_race_time(menu->text, (int32_t)s->profile->records[split][track][1][speed].time,
                            x, menu->rows[row++], 18, 18, menu->link_mode);
        ++row;
    }
    const bool choosing = s->default_name &&
                          (s->focus == SHIP_RECORD_CONTINUE || s->focus == SHIP_RECORD_NAME);
    if (choosing && (ship_menu_input(s->input, 0) || ship_menu_input(s->input, 1))) {
        s->focus = s->focus == SHIP_RECORD_CONTINUE ? SHIP_RECORD_NAME : SHIP_RECORD_CONTINUE;
        ship_sound_effect_play(s->sound, s->spatial, 22, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
    }
    const int32_t name_color = choosing && s->focus == SHIP_RECORD_NAME ? 18 : 15;
    ship_menu_message(menu, 0x107, x, menu->rows[row++], name_color);
    if (choosing) {
        ship_text_string(menu->text, (const uint8_t *)s->default_name, x, menu->rows[row],
                         name_color, menu->link_mode, menu->font_override);
        ship_menu_message(menu, 0xd4, x, menu->rows[row + 1],
                          s->focus == SHIP_RECORD_CONTINUE ? 18 : 15);
        if (!ship_menu_input(s->input, 5)) return false;
        if (s->focus == SHIP_RECORD_NAME) {
            c->character_count = 0;
            for (unsigned i = 0; i < 8 && s->default_name[i]; ++i) {
                const int32_t index = ship_text_index((uint8_t)s->default_name[i],
                                                      s->alphabet, s->last_character);
                if (index >= 0) c->edit_indices[c->character_count++] = (uint8_t)index;
            }
            memset(c->flags, 0, sizeof c->flags);
            c->alphabet_index = c->character_count ? delete_index(s) : 2; /* Erase or A */
            c->confirm_selected = 0;
            s->focus = SHIP_RECORD_EDIT;
            if (s->text) ship_text_want(s->text);
            ship_sound_effect_play(s->sound, s->spatial, 7, 255, 15, 15, 256, (ShipSoundPhase){0, 0});
            return false;
        }
    } else {
        const bool on_exit = c->confirm_selected != 0;
        if (s->default_name && ship_menu_input(s->input, 4))
            s->focus = SHIP_RECORD_EDIT_PAD;
        const ShipNameField field = {
            .x = x, .y = menu->rows[row], .prompt_y = menu->rows[row + 1],
            .selected_color = 15, .color = 18, .scene = 15, .prompt_color = 18,
        };
        const int32_t result = ship_name_edit(s, &s->racers[player], player, &field);
        if (s->default_name) {
            if (result == 1) s->focus = SHIP_RECORD_CONTINUE;
            else if (on_exit && !c->confirm_selected) {
                s->focus = SHIP_RECORD_EDIT;
                if (s->text) ship_text_want(s->text);
            }
            if (s->text && (s->focus != SHIP_RECORD_EDIT || c->confirm_selected))
                s->text->hold = s->text->count = 0;
        }
        if (result != 1) return false;
    }
    for (unsigned i = 0; i < 2; ++i) {
        if (!c->entry.pending[i]) continue;
        RecordEntry *record = &s->profile->records[split][track][1 - i][speed];
        if (choosing) memcpy(record->name, s->default_name, sizeof record->name);
        else {
            for (unsigned j = 0; j < 9; ++j)
                record->name[j] = character(s->commit_alphabet, s->commit_size, c->edit_indices[j]);
            record->name[8] = 0;
        }
    }
    c->entry.any = 0;
    memset(c->edit_indices, 0, 8);
    return true;
}
