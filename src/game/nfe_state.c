/* Retail NFE selection, input, directory, records and challenge-page state.
 * Game-code notice: src/game/UPSTREAM_NOTICE. */
#include "nfe_state.h"
#include "asset.h"
#include "game_scalars.h"
#include "progression.h"
#include "resources.h"
#include <libapi.h>
#include "ship_abort.h"
#include <string.h>

_Static_assert(sizeof(CodeState) == 60 && offsetof(CodeState, flags) == 9, "NFE code state");
_Static_assert(offsetof(PlayerProfile, race_awards) == 0x1b80, "NFE score backing");
_Static_assert(sizeof(PlayerProfile) >= 0x1b80 + 0x6f0, "NFE score extent");
_Static_assert(sizeof(ShipFrontendPad) == 10, "NFE pad row");
_Static_assert(sizeof(ShipFrontendMenuItem) == 0xe8, "NFE scalar item");
_Static_assert(sizeof(ShipFrontendMenuPage) == 0xed2, "NFE scalar page");
_Static_assert(8 * sizeof(ShipFrontendMenuPage) + offsetof(ShipFrontendMenuPage, items[3].enabled) == 0x7a2c,
               "Challenge category gate");
_Static_assert(8 * sizeof(ShipFrontendMenuPage) + offsetof(ShipFrontendMenuPage, selected) == 0x8558,
               "Challenge category selection");
_Static_assert(9 * sizeof(ShipFrontendMenuPage) + offsetof(ShipFrontendMenuPage, items[0].enabled) == 0x8646,
               "Challenge availability rows");
_Static_assert(9 * sizeof(ShipFrontendMenuPage) + offsetof(ShipFrontendMenuPage, selected) == 0x942a,
               "Challenge slot selection");
_Static_assert(offsetof(PlayerProfile, challenge_unlocks) == 0x1f21, "Challenge cells");

void ship_frontend_state_reset(PlayerProfile *profile, CodeState *codes, uint8_t flags[16])
{
    /* Retail's by-value memset reads its length from bytes 8..11. */
    if (codes->edit_indices[8] || codes->flags[0] || codes->flags[1] || codes->flags[2]) abort();
    memset(flags, 0, 16);
    ship_code_flags_set(codes);
    uint8_t *scores = (uint8_t *)profile + offsetof(PlayerProfile, race_awards);
    memset(scores, 0, 0x6f0);
    for (unsigned i = 0; i < 8; ++i)
        profile->best[i / 4][i % 4].time = INT32_MAX; /* a host value: menus and races read it */
    ship_progression_unlock(profile, 0);
}

int32_t ship_frontend_pad_button(const ShipFrontendPad *pad)
{
    if (pad->type == 0x2300)
        for (unsigned i = 0; i < 3; ++i)
            if (pad->axis[i]) return -0x7010 + (int32_t)i;
    for (unsigned bit = 16; bit-- > 8;)
        if (pad->buttons & (1u << bit)) return (int16_t)(1u << bit);
    return 0;
}

void ship_frontend_card_clear(uint8_t slots[15][88], const char *empty_label)
{
    for (unsigned i = 0; i < 15; ++i) {
        slots[i][0] = 0;
        strcpy((char *)slots[i] + 0x2b, empty_label);
        slots[i][0xa] = 0;
        slots[i][0xb] = 0;
        slots[i][0x4b] = 1;
    }
}

void ship_frontend_challenge_page(ShipFrontendMenuPage *pages, const PlayerProfile *profile,
                                  int32_t page, int32_t mode)
{
    /* 800dfa1c: mode 2 reads from profile +0x1f69, one byte into the
     * championship result bank, not a third initialized Challenge row bank. */
    if ((uint32_t)mode > 2) abort();
    const uint8_t *cells = (const uint8_t *)profile + offsetof(PlayerProfile, challenge_unlocks) + mode * 36;
    pages[8].items[3].enabled = cells[2 * 9 + 8] != 0;
    if ((uint32_t)page - 8u < 2u) {
        static const unsigned columns[4] = {0, 2, 1, 3};
        const uint16_t category = (uint16_t)pages[8].selected;
        if (category < 4)
            for (unsigned i = 0; i < 8; ++i)
                pages[9].items[i].enabled = cells[columns[category] * 9 + i] != 0;
    }
}

void ship_frontend_class_page(ShipFrontendMenuPage *pages, const PlayerProfile *profile,
                              int32_t page, int32_t mode, uint8_t link_status)
{
    if (page != 4 || !(((pages[3].selected == 3 ||
        (pages[3].selected == 6 && pages[39].selected == 2)) && link_status == 2) ||
        (pages[40].selected == 2 && link_status == 0))) return;
    if ((uint32_t)mode >= 2) abort();
    for (unsigned i = 0; i < 4; ++i)
        pages[4].items[i].enabled = profile->trial_unlocks[mode][i][0];
    for (;;) {
        int32_t selected = pages[4].selected;
        if ((uint32_t)selected >= 16) abort();
        if (pages[4].items[selected].enabled) return;
        pages[4].selected--;
    }
}

int32_t ship_frontend_mode(const ShipFrontendSelection *state)
{
    if (((state->screen == 5 || (state->screen == 6 && state->option == 3)) &&
         state->link_status == 2) || (state->link_option == 3 && !state->link_status))
        return 2;
    return state->speed == 1 ? 0 : 1;
}

int32_t ship_frontend_track(const ShipFrontendSelection *state)
{
    int32_t mode = ship_frontend_mode(state);
    if (mode == 2) return state->challenge_track + 9;
    return (int32_t)((uint32_t)ship_challenge_track(state->track, mode) + 1u);
}

void ship_frontend_records_defaults(PlayerProfile *records, uint32_t *color,
                                    const char names[17][9],
                                    const int16_t times[22][4][4],
                                    int32_t slot, int32_t mode)
{
    if (slot != -1) return;
    if ((uint32_t)mode >= 2) abort();
    unsigned index = 0, column = (mode != 1) * 2;
    for (unsigned row = 0; row < 22; ++row) {
        for (unsigned i = 0; i < 4; ++i) {
            RecordEntry *first = &records->records[mode][row][0][i];
            strcpy((char *)first->name, names[index]);
            first->ship_class = (uint8_t)*color;
            first->time = (uint32_t)(int32_t)times[row][i][column];
            index = (index + 1) % 17;
            RecordEntry *second = &records->records[mode][row][1][i];
            strcpy((char *)second->name, names[index]);
            second->ship_class = (uint8_t)*color;
            second->time = (uint32_t)(int32_t)times[row][i][column + 1];
            *color = (*color + 1u) & 7u;
            index = (index + 1) % 17;
        }
    }
}

void ship_frontend_controls_pack(uint8_t config[160], const ShipControlMap *map)
{
    static const uint8_t actions[8] = {5, 1, 0, 2, 4, 3, 6, 7};
    for (unsigned player = 0; player < 2; ++player)
        for (unsigned mode = 0; mode < 3; ++mode)
            for (unsigned i = 0; i < 8; ++i)
                ship_asset_put16(config + 0x34 + player * 54 + mode * 18 + i * 2,
                                 map->action[actions[i]][player][mode]);
}

void ship_frontend_controls_defaults(uint8_t config[160])
{
    static const uint16_t rows[3][8] = {
        {0x4000, 0x2000, 0x1000, 0x8000, 0x100, 0x200, 0x800, 0x400},
        {0x8ff1, 0x8ff0, 0, 0x1000, 0x8ff2, 0x800, 0x2000, 0},
        {0x4000, 0x2000, 0x1000, 0x8000, 0x100, 0x200, 0x800, 0x400}};
    for (unsigned player = 0; player < 2; ++player)
        for (unsigned row = 0; row < 3; ++row)
            for (unsigned i = 0; i < 8; ++i)
                ship_asset_put16(config + 52 + player * 54 + row * 18 + i * 2, rows[row][i]);
}

void ship_frontend_class_availability(ShipFrontendMenuPage *pages, const PlayerProfile *profile,
                                       int32_t mode)
{
    if ((uint32_t)mode > 2) abort();
    for (unsigned i = 0; i < 4; ++i) {
        const UnlockRow *row = &profile->unlocks.rows[i];
        pages[4].items[i].enabled = mode == 2 ? row->modes[0] == 1 || row->modes[1] == 1 :
            row->modes[mode] == 1;
    }
}

void ship_frontend_record_pages(ShipFrontendMenuPage *pages, const PlayerProfile *profile,
                                int32_t mode)
{
    unsigned field = (uint8_t)pages[4].selected;
    if (field >= 4 || (uint32_t)mode > 2) abort();
    const UnlockRow *row = &profile->unlocks.rows[field];
    if (mode != 2) {
        for (unsigned i = 0; i < 8; ++i) {
            int enabled = row->tracks[ship_challenge_track(i, mode)] == 1;
            pages[5].items[i].enabled = (int16_t)enabled;
        }
    }
    for (unsigned i = 0; i < 6; ++i) {
        int enabled = row->tracks[ship_challenge_track(i, 2)] == 1;
        pages[32].items[i].enabled = (int16_t)enabled;
    }
    for (unsigned i = 0; i < 8; ++i) {
        /* Mode two reads the next serialized row before accepting it. */
        uint8_t value = ((const uint8_t *)profile)[offsetof(PlayerProfile, unlocks) +
            field * sizeof(UnlockRow) + offsetof(UnlockRow, groups) + (unsigned)mode * 8 + i];
        pages[6].items[i].enabled = pages[7].items[i].enabled = mode == 2 || value == 1;
    }
}

void ship_frontend_card_events_open(uint32_t software[4], uint32_t hardware[4])
{
    static const uint16_t specs[4] = {4, 0x8000, 0x100, 0x2000};
    for (unsigned i = 0; i < 4; ++i)
        software[i] = (uint32_t)OpenEvent(0xf4000001u, specs[i], 0x2000, NULL);
    for (unsigned i = 0; i < 4; ++i)
        hardware[i] = (uint32_t)OpenEvent(0xf0000011u, specs[i], 0x2000, NULL);
    for (unsigned i = 0; i < 4; ++i) EnableEvent(software[i]);
    for (unsigned i = 0; i < 4; ++i) EnableEvent(hardware[i]);
}

int32_t ship_frontend_card_wait(const uint32_t events[4])
{
    for (;;) {
        for (unsigned i = 0; i < 4; ++i) {
            int ready = TestEvent(events[i]) == 1;
            if (ready) return (int32_t)i;
        }
    }
}

int32_t ship_frontend_card_load_wait(const uint32_t events[4])
{
    for (;;) {
        for (unsigned i = 0; i < 4; ++i) {
            int ready = TestEvent(events[i]) == 1;
            if (ready) return (int32_t)i;
        }
    }
}

void ship_frontend_card_import(RosterEntry *settings, uint8_t card[0x118],
                                const uint8_t *player, const uint8_t *flags, const char *label)
{
    ship_asset_put16(card, settings->display_offset_x);
    ship_asset_put16(card + 2, settings->display_offset_y);
    card[4] = settings->card_entry_04; card[5] = settings->weapons_enabled;
    card[6] = settings->card_entry_06; card[7] = settings->camera_preset;
    /* Retail copies the contiguous name bytes, even past the first name slot. */
    const char *const names[] = {settings->local_p1_name, settings->local_p2_name,
                                 settings->remote_p1_name, settings->remote_p2_name};
    unsigned length = 0;
    for (unsigned i = 0; i < 4 && length < 31; ++i) {
        for (unsigned j = 0; j < sizeof settings->local_p1_name && length < 31; ++j) {
            if (!names[i][j]) goto name_done;
            card[0xa0 + length++] = (uint8_t)names[i][j];
        }
    }
name_done:
    card[0xa0 + length] = 0;
    ship_asset_put16(card + 0x08, settings->music_volume);
    ship_asset_put16(card + 0x0a, settings->sfx_volume);
    ship_asset_put16(card + 0x0c, settings->card_word_0c);
    ship_asset_put16(card + 0x0e, settings->card_word_0e);
    card[0x10] = card[0x11] = settings->music_selection;
    card[0x12] = settings->mono_audio; card[0x13] = settings->track_id;
    card[0x15] = settings->speed_class; card[0x16] = *player;
    ship_asset_put16(card + 0x1a, 0);
    card[0xc0] = settings->p1_twist_center_offset;
    card[0xc1] = (uint8_t)settings->p2_twist_center_offset;
    card[0xc2] = settings->p1_twist_endpoint; card[0xc3] = settings->p2_twist_endpoint;
    card[0xc4] = settings->p1_twist_dead_zone; card[0xc5] = settings->p2_twist_dead_zone;
    card[0xc6] = card[0xc7] = card[0xc8] = 0;
    ship_asset_put16(card + 0xca, 0);
    strcpy((char *)card + 0xcc, label);
    ship_asset_put16(card + 0xf6, 10);
    for (unsigned offset = 0xf8; offset <= 0x10c; offset += 2)
        ship_asset_put16(card + offset, 0);
    settings->entrant_count = settings->configured_grid_size;
    card[0x111] = settings->configured_grid_size; card[0x115] = *flags;
}

int32_t ship_frontend_unlock_refresh(PlayerProfile *profile, uint8_t flags[16],
                                    ShipFrontendMenuPage *pages, const uint8_t *link_status)
{
    for (int32_t cls = 0; cls < 2; ++cls) {
        int32_t completed = -1;
        for (unsigned field = 0; field < 4; ++field) {
            unsigned count = 0;
            for (int32_t i = 0; i < 8; ++i) {
                int32_t track = ship_challenge_track(i, cls);
                for (unsigned j = 0; j < 8; ++j) {
                    count += profile->race_awards[track][field][j] != 0;
                }
            }
            if (count == 64) completed = (int32_t)field;
        }
        for (unsigned field = 0; field < 4; ++field) {
            if (completed >= 0) profile->unlocks.rows[field].tracks[ship_challenge_track(1 - cls, 2)] = 1;
            if (completed > 0) profile->unlocks.rows[field].tracks[ship_challenge_track(3 - cls, 2)] = 1;
            if (completed >= 2) profile->unlocks.rows[field].tracks[ship_challenge_track(5 - cls, 2)] = 1;
            if (completed >= 3) flags[2] = 1;
        }
    }
    ShipFrontendSelection selection = {.screen=pages[3].selected, .option=pages[39].selected,
        .link_option=pages[40].selected,
        .speed=(int16_t)ship_asset_u16((const uint8_t *)pages + 0x28c0e), .link_status=*link_status};
    ship_frontend_record_pages(pages, profile, ship_frontend_mode(&selection));
    unsigned slot = 0;
    while (slot < 6 && !pages[32].items[slot].enabled) ++slot;
    return slot != 6;
}

void ship_frontend_card_events_clear(const uint32_t events[4])
{
    for (unsigned i = 0; i < 4; ++i) TestEvent(events[i]);
}

size_t ship_frontend_text_lines(uint8_t **lines, size_t capacity, uint8_t *text, uint32_t size)
{
    uint8_t *p = text, *end = text + size;
    size_t i = 0;
    for (; p < end; ++i) {
        if (i == capacity) abort();
        lines[i] = p;
        while (p < end && *p != '\r') ++p;
        if (end - p < 2) abort();
        *p++ = 0;
        *p++ = 0;
        ship_text_map_symbols(lines[i]);
    }
    return i;
}
