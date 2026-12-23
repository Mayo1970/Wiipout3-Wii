/* Retail NFE drawing. Game-code notice: src/game/UPSTREAM_NOTICE. */
#include "game_main.h"
#include "cheats.h"
#include "game_state.h"
#include "game_scalars.h"
#include "asset.h"
#include "effects.h"
#include "progression.h"
#include "progression_awards.h"
#include "scene_record.h"
#include "scene_overlay.h"
#include <assert.h>
#include <stdio.h>
#include "ship_abort.h"
#include <string.h>

static _Noreturn void frontend_undrawn(const char *what, int32_t screen)
{
    fprintf(stderr, "[G] frontend: %s for screen %d is not implemented\n", what, (int)screen);
    abort();
}

/* 80105b78 consumes the general packet cursor (80198620), not the
 * extended font's indexed pool (801cd94c). Both link into this frame's OT. */
static void frontend_string(ShipGame *game, ShipExtendedTextRenderer *text, const void *string,
                            int32_t x, int32_t y, int32_t mode)
{
    ShipTextRenderer basic = text->base;
    basic.next = (POLY_FT4 *)game->renderer.packets;
    ship_text_string(&basic, string, x, y, mode, race_split_screen, game->frontend.quit);
    game->renderer.packets = (uint8_t *)basic.next;
}

static const uint8_t *frontend_message(const ShipGame *game, unsigned id)
{
    return ((const uint8_t *const *)game->language.strings)[id];
}

/* 800c6538: circuit and lap records for all four speed classes. */
static void frontend_records(ShipGame *game, ShipExtendedTextRenderer *text)
{
    const ShipFrontendRuntime *front = &game->frontend;
    const ShipExecutableData *exe = &game->executable;
    const int mode = front->screen == 29;
    const unsigned id = ship_asset_u16(front->pages[front->screen].title + 0x4a);
    int family = 0;
    const int circuit = ship_challenge_class((int32_t)id, &family);
    const unsigned track = ship_challenge_track(circuit, family);
    const char (*tracks)[8][64] = (const char (*)[8][64])ship_executable_at(exe, 0x80174df8, 3 * 8 * 64);
    const char (*teams)[64] = (const char (*)[64])ship_executable_at(exe, 0x80175578, 8 * 64);
    const uint8_t (*classes)[8] = (const uint8_t (*)[8])ship_executable_at(exe, 0x801749d8, 4 * 8);
    const int shade = game->text_shade;
    char heading[128];
    snprintf(heading, sizeof heading, "%s / %s", frontend_message(game, family == 2 ? 222 : 326 - family),
             tracks[family][circuit]);
    ship_text_extended_string(text, frontend_message(game, mode ? 95 : 94), 28, 65, 16, 11, shade);
    ship_text_extended_string(text, (const uint8_t *)heading, 36, 94, 8, 8, shade);
    int y = 104;
    for (unsigned kind = 0; kind < 2; ++kind) {
        ship_text_extended_string(text, frontend_message(game, 179 - kind), 36, y, 8, 7, shade);
        for (unsigned speed = 0; speed < 4; ++speed) {
            y += 10;
            const RecordEntry *record = &player_profile.records[mode][track][kind][speed];
            const unsigned time = record->time;
            char clock[20];
            snprintf(clock, sizeof clock, "%u:%02u.%02u", time / 6000, time / 100 % 60, time % 100);
            ship_text_extended_string(text, classes[speed], 36, y, 8, 8, shade);
            ship_text_extended_string(text, record->name, 120, y, 8, 8, shade);
            if (record->ship_class < 8)
                ship_text_extended_string(text, (const uint8_t *)teams[ship_challenge_craft_order(record->ship_class)],
                                          248, y, 8, 8, shade);
            ship_text_extended_string(text, (const uint8_t *)clock, 376, y, 8, 8, shade);
        }
        y += 10;
    }
}

/* 800c4a20's championship block: each round's track icon and frame, then the
 * best result's round points, name, total and (at the class maximum) time. */
static void frontend_class_records(ShipGame *game, ShipFrontendDraw *draw, ShipExtendedTextRenderer *text)
{
    ShipFrontendRuntime *front = &game->frontend;
    const int16_t course = front->pages[front->screen].selected;
    /* NFE 800e05cc: the points a full class sweep scores. */
    static const int32_t maxima[4] = {40, 40, 40, 80};
    const uint8_t *ranges = ship_executable_at(&game->executable, 0x80175ca0, 4 * 3);
    const ShipFrontendSelection selection = ship_game_frontend_selection(front->pages);
    const int32_t mode = ship_frontend_mode(&selection);
    assert(course >= 0 && course < 4 && mode >= 0 && mode < 4);
    const uint8_t first = ranges[course * 3], last = ranges[course * 3 + 1];
    assert(first <= last && last - first < 8 && last < 8);
    const BestRound *best = &player_profile.best[mode][course];
    char line[32];
    snprintf(line, sizeof line, "%s %s", frontend_message(game, 98), frontend_message(game, 195));
    frontend_string(game, text, line, 0x1c, 0x1b, 2);
    for (int32_t i = first; i <= last; ++i) {
        const int32_t x = (i - first) * 0x38;
        ship_frontend_texture(draw, front->textures[i + (mode == 1 ? 0x5b : 0xa6)], (int16_t)(x + 0x1e), 0x75, 0, 0);
        ship_frontend_texture(draw, front->textures[0x6b], (int16_t)(x + 0x1c), 0x73, 0, 0);
        if (!best->points) continue;
        snprintf(line, sizeof line, "%d", best->rounds[i - first]);
        frontend_string(game, text, line, x + (line[0] == '1' ? 0x1b : 0x1f), 0x87, 8);
        ship_frontend_box(draw, x + 0x1c, 0x82, 0x36, 0xd, 0);
    }
    if (!best->points) return;
    frontend_string(game, text, best->name, 0x1c, 0x9b, 1);
    snprintf(line, sizeof line, "%d", best->points);
    frontend_string(game, text, line, 0xf8, 0x9b, 1);
    if (best->points != maxima[course]) return;
    int32_t value = best->time;
    const int32_t digit = value % 10;
    value /= 10;
    const int32_t tenths = value % 10;
    value /= 10;
    snprintf(line, sizeof line, "%d:%02d.%d%d", value / 60, value % 60, tenths, digit);
    frontend_string(game, text, line, 0x1c, 0xad, 1);
}

/* 800c7490: refresh awards (801018f0), then the eight challenge rows' status
 * icons for the page-8 selection: 3 gold, 2 silver, 1 bronze, 0 none. */
static void frontend_challenge_progress(ShipGame *game, ShipFrontendDraw *draw)
{
    ShipFrontendRuntime *front = &game->frontend;
    const ShipProgressionAwards awards = {
        .profile = &player_profile, .entry = &frontend_code_state, .notes = &front->notes,
        .messages = (const uint8_t *const *)game->language.strings,
        .class_ranges = ship_executable_at(&game->executable, 0x80175ca0, 9),
        .special_reward = &front->special_reward,
        .class_rewards = ship_executable_at(&game->executable, 0x80175eec, 2), .mode = race_phase,
    };
    ship_progression_awards(&awards);
    /* Retail leaves the index unset for other selections. */
    static const uint8_t order[4] = {0, 2, 1, 3};
    const int16_t selection = front->pages[8].selected;
    if (selection < 0 || selection > 3) abort();
    const ShipFrontendSelection pages = ship_game_frontend_selection(front->pages);
    const int32_t mode = ship_frontend_mode(&pages);
    if (mode < 0 || mode > 1) abort();
    const uint8_t *status = player_profile.challenge_results[mode][order[selection]];
    const QuadTextureResource *const *items = draw->textures;
    for (int32_t row = 0; row < 8; ++row) {
        const uint8_t type = status[row];
        if (type < 1 || type > 3) continue;
        ship_frontend_texture(draw, items[0x11 - type], 0xf7, (int16_t)(0x2f + row * 0x12), 0, 0);
        ship_frontend_texture(draw, items[0x14 - type], 0xf7,
                              (int16_t)(items[14]->pixel_height + row * 0x12 + 0x2c), 0, 2);
    }
}

static const char *frontend_bounded(const char *text, size_t size)
{
    if (!memchr(text, 0, size)) abort();
    return text;
}

/* 800cdd60: the challenge result panel: class, track and craft, then each
 * heat's two quads and RESULT->kind's targets (other kinds draw no targets). */
static void frontend_challenge_result(ShipGame *game, ShipFrontendDraw *draw, ShipExtendedTextRenderer *text)
{
    extern const char format_speed_class[], result_format_name[], format_placing[], format_score[];
    extern const char ordinal_st[], ordinal_nd[], ordinal_rd[], ordinal_th[];
    extern const int32_t challenge_track_order_one[8];
    static const uint8_t underline[4] = {0xb6, 0xb8, 0xb7, 0xb9};
    const ChallengeResult *result = &game->challenge;
    const ShipFrontendRuntime *front = &game->frontend;
    const ShipExecutableData *exe = &game->executable;
    const char (*speeds)[8] = (const char (*)[8])ship_executable_at(exe, 0x801749b8, 8 * 8);
    const char (*tracks)[64] = (const char (*)[64])ship_executable_at(exe, 0x801749f8, 32 * 64);
    const char (*teams)[64] = (const char (*)[64])ship_executable_at(exe, 0x80175378, 8 * 64);
    const int32_t shade = game->text_shade, kind = result->kind;
    char line[256];
    if (result->speed_class > 7) abort();
    snprintf(line, sizeof line, format_speed_class, frontend_bounded(speeds[result->speed_class], 8));
    ship_text_extended_string(text, (const uint8_t *)line, 0x1c, 0x2f, 16, 10, shade);
    const ShipFrontendSelection selection = ship_game_frontend_selection(front->pages);
    const int32_t mode = ship_frontend_mode(&selection), heat = result->track - 1;
    /* 80117c64 returns register residue for other modes. */
    if (mode < 0 || mode > 2 || (mode == 1 && (heat < 0 || heat > 7))) abort();
    int32_t unused_class;
    const int32_t name = mode * 8 + ship_challenge_class(ship_progression_track(heat, mode, challenge_track_order_one),
                                                         &unused_class);
    if (name >= 32) abort();
    snprintf(line, sizeof line, result_format_name, frontend_bounded(tracks[name], 64));
    ship_text_extended_string(text, (const uint8_t *)line, 0x1c, 0x41, 16, 10, shade);
    snprintf(line, sizeof line, result_format_name,
             frontend_bounded(teams[ship_challenge_craft_order(result->player_ship)], 64));
    ship_text_extended_string(text, (const uint8_t *)line, 0x1c, 0x53, 16, 10, shade);
    for (int32_t i = 0; i < 3; ++i) {
        const int16_t y = (int16_t)(0x71 + i * 0x12);
        ship_frontend_texture(draw, draw->textures[0xe + i], 0x1c, y, 0, 0);
        ship_frontend_texture(draw, draw->textures[0x11 + i], 0x1c, (int16_t)(y + 0xc), 0, 2);
        if (kind > 3) continue;
        if (i == 2 && kind == 3) ship_frontend_texture(draw, draw->textures[underline[kind]], 0x8c, 0xb3, 0, 2);
        if (kind == 0 || kind == 3) {
            const uint8_t place = result->place[i];
            const char *suffix = place == 1 ? ordinal_st : place == 2 ? ordinal_nd : place == 3 ? ordinal_rd : ordinal_th;
            snprintf(line, sizeof line, format_placing, place, suffix);
            ship_text_extended_string(text, (const uint8_t *)line, 0x8c, y, 16, 10, shade);
        }
        if (kind == 2) ship_text_extended_time(text, result->time[i], 0x8c, y, 16, 0, 0, 0x80, 10);
        if (kind == 3) ship_text_extended_time(text, result->time[i], 0xfc, y, 16, 0, 1, 0x80, 10);
        if (kind == 1 || kind == 3) {
            snprintf(line, sizeof line, format_score, result->score[i]);
            ship_text_extended_string(text, (const uint8_t *)line, kind == 1 ? 0x8c : 0x16c, y, 16, 10, shade);
        }
        if (i == 2 && kind != 3) ship_frontend_texture(draw, draw->textures[underline[kind]], 0x8c, 0xb3, 0, 2);
    }
}

/* 800c4a20: the class page's mode title (or championship records), item
 * label and four class icons. */
static void frontend_class_page(ShipGame *game, ShipFrontendDraw *draw, ShipExtendedTextRenderer *text)
{
    ShipFrontendRuntime *front = &game->frontend;
    const ShipFrontendMenuPage *pages = front->pages, *page = &pages[front->screen];
    const int16_t mode = pages[3].selected, option = pages[39].selected, link = pages[40].selected;
    const uint8_t role = race_link_mode;
    char title[32];
    if (((mode == 3 || (mode == 6 && option == 2)) && role == 2) || (link == 2 && role == 0)) {
        frontend_class_records(game, draw, text);
    } else if (mode == 1) {
        if (game->display_mode == 1) snprintf(title, sizeof title, "%s", frontend_message(game, 95));
        else snprintf(title, sizeof title, "%s %s", frontend_message(game, 95), frontend_message(game, 195));
        frontend_string(game, text, title, 0x1c, 0x1b, 2);
    } else {
        unsigned id = 97;
        if (((mode == 0 || (mode == 6 && option == 0)) && role == 2) || (link == 0 && role == 0)) id = 285;
        else if (((mode == 5 || (mode == 6 && option == 3)) && role == 2) || (link == 3 && role == 0)) id = 222;
        snprintf(title, sizeof title, "%s %s", frontend_message(game, id), frontend_message(game, 195));
        frontend_string(game, text, title, 0x1c, 0x1b, 2);
    }
    frontend_string(game, text, page->items[(uint8_t)page->selected].retained, 0x1c, 0x2e, 1);
    for (int j = 0; j < 4; ++j) {
        if (!page->items[j].enabled) continue;
        const int16_t x = (int16_t)(j * 0x31 + 0x1c);
        ship_menu_target(5, j, x, 0x48, 0x31, 24);
        if (j == page->selected) ship_frontend_texture(draw, front->textures[0xb2 + j], x, 0x48, 0, 0);
        else ship_frontend_texture(draw, front->textures[0xae + j], x, 0x48, 0, 2);
    }
}

/* 800c5214: per-track unlocks and award medals of the selected class. */
static void frontend_class_awards(ShipGame *game, ShipFrontendDraw *draw)
{
    ShipFrontendRuntime *front = &game->frontend;
    const uint8_t field = (uint8_t)front->pages[front->screen].selected;
    const ShipFrontendSelection selection = ship_game_frontend_selection(front->pages);
    const int32_t mode = ship_frontend_mode(&selection);
    assert(field < 4 && mode >= 0 && mode < 2);
    const UnlockRow *row = &ship_cheats_profile(game)->unlocks.rows[field];
    for (int i = 0; i < 8; ++i) {
        const uint8_t track = (uint8_t)ship_challenge_track(i, mode);
        assert(track < 22);
        if (!row->tracks[track]) continue;
        const int16_t x = (int16_t)(i * 56);
        ship_frontend_texture(draw, front->textures[i + (mode == 1 ? 0x5b : 0xa6)], x + 30, 0x60, 0, 0);
        ship_frontend_texture(draw, front->textures[0x6b], x + 28, 0x5e, 0, 0);
        for (int j = 0; j < 8; ++j) {
            if (!row->groups[mode][j]) continue;
            const int32_t order = ship_challenge_track_order(j);
            assert(order >= 0 && order < 8);
            const uint8_t award = player_profile.race_awards[track][field][order];
            const int16_t y = (int16_t)(j * 9);
            static const uint8_t flags[4] = {6, 6, 2, 2};
            ship_frontend_texture(draw, front->textures[j + 0x4f], x + 29, y + 0x71, 0, flags[award < 4 ? award : 0]);
            if (award >= 1 && award <= 3)
                ship_frontend_texture(draw, front->textures[0x4b + award], x + 28, y + 0x70, 0, 0);
        }
    }
}

/* 800c339c: the selected track's lap count, length and two record times. */
static void frontend_track_records(ShipGame *game, ShipFrontendDraw *draw, ShipExtendedTextRenderer *text)
{
    ShipFrontendRuntime *front = &game->frontend;
    const ShipFrontendMenuPage *pages = front->pages;
    /* NFE 800e070c. */
    static const uint8_t defaults[2][8][2] = {
        {{3, 20}, {5, 50}, {4, 30}, {3, 80}, {4, 10}, {3, 50}, {4, 40}, {6, 4}},
        {{3, 39}, {4, 68}, {4, 32}, {4, 88}, {3, 48}, {2, 20}, {3, 30}, {3, 69}},
    };
    const ShipFrontendSelection selection = ship_game_frontend_selection(pages);
    const int32_t mode = ship_frontend_mode(&selection);
    const int16_t selected = pages[front->screen].selected;
    const uint8_t field = (uint8_t)pages[4].selected;
    const uint8_t track = (uint8_t)(mode == 1 ? ship_challenge_track(selected, 1) : selected);
    const int records = pages[3].selected == 1;
    assert(mode >= 0 && mode < 2 && track < 8 && field < 4);
    char line[16];
    for (int i = 0; i < 3; ++i) {
        ship_text_extended_string(text, frontend_message(game, 300 + i), 0x111, 0x5d + i * 0x14, 9, 8, game->text_shade);
        ship_frontend_texture(draw, front->textures[187], 0x115, 0x60 + i * 0x14, 0, 10);
    }
    snprintf(line, sizeof line, "%d.%02d", defaults[mode][track][0], defaults[mode][track][1]);
    ship_text_extended_string(text, (const uint8_t *)line, 0x111, 0x69, 9, 8, game->text_shade);
    const uint8_t best = (uint8_t)ship_challenge_track(selected, mode);
    assert(best < 22);
    for (int i = 0; i < 2; ++i) {
        const int16_t time = (int16_t)player_profile.records[records][best][i][field].time;
        const int16_t tenths = (int16_t)(time / 10), digit = (int16_t)(time % 10), seconds = (int16_t)(tenths / 10);
        snprintf(line, sizeof line, "%d:%02d.%d%d", (int16_t)(seconds / 60), (int16_t)(seconds % 60),
                 (int16_t)(tenths % 10), digit);
        ship_text_extended_string(text, (const uint8_t *)line, 0x111, 0x7d + i * 0x14, 9, 8, game->text_shade);
    }
}

/* 800c477c: the track page's names, track pictures and records panel. */
static void frontend_track_page(ShipGame *game, ShipFrontendDraw *draw, ShipExtendedTextRenderer *text)
{
    ShipFrontendRuntime *front = &game->frontend;
    ShipFrontendMenuPage *pages = front->pages, *page = &pages[front->screen];
    static const uint8_t rows[4] = {0x60, 0x78, 0x90, 0xa8}; /* NFE menu_item_row_y */
    for (int i = 0; i < 8; ++i) {
        const ShipFrontendSelection selection = ship_game_frontend_selection(pages);
        const int32_t mode = ship_frontend_mode(&selection);
        assert(mode >= 0 && mode < 4);
        strcpy((char *)pages[5].items[i].retained,
               (const char *)ship_executable_at(&game->executable, 0x801749f8u + ((uint32_t)mode << 9) + ((uint32_t)i << 6), 64));
        if (!page->items[i].enabled) continue;
        const int16_t x = i & 1 ? 0x94 : 0x1c, y = rows[i / 2];
        ship_menu_target(6, i, x, y, 0x78, 24);
        ship_frontend_texture(draw, front->textures[(mode == 1 ? 0x9e : 0x63) + i], x, y + 0x11, 0, 2);
        if (i == page->selected) {
            ship_frontend_box(draw, 0x10c, 0x58, 0x98, 0x70, 0);
            frontend_track_records(game, draw, text);
            ship_frontend_texture(draw, front->textures[0x8f + i * 2], x, y, 0, 0);
        } else ship_frontend_texture(draw, front->textures[0x8e + i * 2], x, y, 0, 0);
    }
    frontend_string(game, text, frontend_message(game, 0xc4), 0x1c, 0x1b, 2);
    frontend_string(game, text, page->items[page->selected].retained, 0x1c, 0x2e, 1);
}

/* 800c387c: the four ratings of team row ROW. */
static void frontend_team_ratings(ShipGame *game, ShipFrontendDraw *draw, ShipExtendedTextRenderer *text, int32_t row)
{
    ShipFrontendRuntime *front = &game->frontend;
    /* NFE 800e0734: per team, the ratings shown after headings 304, 305, 306, then 303. */
    static const uint8_t ratings[9][4] = {
        {1, 4, 4, 5}, {4, 3, 2, 4}, {4, 2, 3, 3}, {3, 3, 3, 3}, {3, 2, 4, 2},
        {3, 2, 5, 3}, {2, 4, 3, 3}, {5, 2, 3, 1}, {10, 3, 3, 3},
    };
    assert(row >= 0 && row < 9);
    ship_frontend_texture(draw, front->textures[49], 0x115, 0xbc, 0, 2);
    ship_frontend_texture(draw, front->textures[48], 0x10c, 0xca, 0, 2);
    static const uint8_t column[4] = {3, 0, 1, 2};
    char label[8];
    for (int i = 0; i < 4; ++i) {
        ship_text_extended_string(text, frontend_message(game, 303 + i), 0x111, 0x5d + i * 0x14, 9, 8, game->text_shade);
        ship_frontend_texture(draw, front->textures[187], 0x115, 0x60 + i * 0x14, 0, 10);
        snprintf(label, sizeof label, "[%02d]", ratings[row][column[i]]);
        ship_text_extended_string(text, (const uint8_t *)label, 0x111, 0x6a + i * 0x14, 9, 8, game->text_shade);
    }
}

/* 800c5724: the team page's craft plates, ratings and selected craft. */
static void frontend_team_page(ShipGame *game, ShipFrontendDraw *draw, ShipExtendedTextRenderer *text)
{
    ShipFrontendRuntime *front = &game->frontend;
    const ShipFrontendMenuPage *page = &front->pages[front->screen];
    static const int16_t rows[4] = {90, 114, 146, 178}; /* NFE record_list_row_y */
    const ShipFrontendSelection selection = ship_game_frontend_selection(front->pages);
    ship_mode_alternate_set(&race_force_class_one, ship_frontend_track(&selection));
    frontend_string(game, text, page->title + 3, 0x1c, 0x1b, 2);
    frontend_string(game, text, page->items[page->selected].retained, 0x1c, 0x2e, 1);
    const int16_t count = (int16_t)ship_asset_u16(page->title + 0x42);
    assert(count <= 8);
    for (int i = 0; i < count; ++i) {
        if (!page->items[i].enabled) continue;
        const int16_t x = i & 1 ? 0x94 : 0x1c, y = rows[i / 2];
        ship_menu_target(front->screen + 1, i, x, y, 0x78, 24);
        int plate = i * 2 + 0x16;
        if (i == page->selected) {
            plate = i * 2 + 0x17;
            int icon = 0x75, index = i * 3;
            if (race_cheat_flags.boosted_handling) icon = 0xc9, index = i;
            else if (race_force_class_one) icon = 0xd1, index = i;
            frontend_team_ratings(game, draw, text, icon == 0xd1 ? 8 : ship_challenge_track_order(i));
            ship_frontend_box(draw, 0x10c, 0x58, 0x98, 0x70, 0);
            if (front->dialog >= 4 && icon == 0x75) icon = front->dialog < 5 ? 0x76 : 0x77;
            ship_frontend_texture(draw, front->textures[icon + index], 0x15f, 0x58, 0, 0x10);
        }
        ship_frontend_texture(draw, front->textures[plate], x, y, 0, 0);
        ship_frontend_texture(draw, front->textures[i + 0x26], x, y + 0x18, 0, 2);
    }
}

/* 800c5510: the language screen. */
static void frontend_language(ShipGame *game, ShipFrontendDraw *draw, ShipExtendedTextRenderer *text)
{
    const ShipFrontendRuntime *front = &game->frontend;
    const ShipFrontendMenuPage *page = &front->pages[1];
    const uint8_t *const *messages = (const uint8_t *const *)game->language.strings;
    const int16_t count = (int16_t)ship_asset_u16(page->title + 0x42);
    ship_text_extended_string(text, messages[190], 29, 195, 18, 1, game->text_shade);
    ship_frontend_box(draw, 28, 122, 110, 66, 0);
    ship_frontend_texture(draw, front->textures[60], 28, 242, 0, 0);
    ship_frontend_texture(draw, front->textures[12], 108, 242, 0, 0);
    ship_text_extended_string(text, page->title + 3, (int16_t)ship_asset_u16(page->title + 0x20),
        (int16_t)ship_asset_u16(page->title + 0x22), 16, 11, game->text_shade);
    /* Immutable NFE data at 800e07ac; no retail stack copy is needed. */
    static const int16_t rows[5] = {126, 134, 142, 150, 158};
    assert(count <= 5);
    for (int i = 0; i < count; ++i) {
        const ShipFrontendMenuItem *item = &page->items[i];
        if (!item->enabled) continue;
        const int x = (int16_t)ship_asset_u16(item->retained + 0xd8);
        ship_text_extended_string(text, item->retained, x, rows[i],
            (int16_t)ship_asset_u16(item->retained + 0x32), i == page->selected ? 7 : 8, game->text_shade);
        ship_menu_target(2, i, 28, rows[i], 110, 8);
    }
}

/* 800c765c: the start screen. */
static void frontend_start(ShipGame *game, ShipFrontendDraw *draw, ShipExtendedTextRenderer *text)
{
    ShipFrontendRuntime *front = &game->frontend;
    ship_menu_target(1, 0, 0, 0, 512, 256);
    const uint8_t *const *messages = (const uint8_t *const *)game->language.strings;
    ship_text_extended_string(text, messages[188], 28, 143, 18, 1, game->text_shade);
    ship_text_extended_string(text, messages[189], 28, 163, 18, 1, game->text_shade);
    ship_frontend_texture(draw, front->textures[58], 280, 208, 0, 0);
    ship_frontend_texture(draw, front->textures[59], 211, 219, 0, 2);
    ship_frontend_texture(draw, front->textures[57], 142, 185, 0, 2);
    ship_frontend_texture(draw, front->textures[61], 211, 194, 0, 2);
    ship_frontend_texture(draw, front->textures[62], 181, 194, 0, 2);
    ship_frontend_texture(draw, front->textures[63], 151, 194, 0, 2);
    ship_frontend_texture(draw, front->textures[56], 151, 219, 0, 2);
    ship_frontend_box(draw, 142, 191, 178, 39, 0);
    ship_frontend_texture_stretch(draw, front->textures[60], 28, 191, 66, 0);
    ship_frontend_texture_stretch(draw, front->textures[12], 108, 191, 66, 0);
    char credits[128];
    snprintf(credits, sizeof credits, "^2000 %s %s", messages[176], messages[286]);
    ship_text_extended_string(text, (const uint8_t *)credits, 146, 208, 9, 8, game->text_shade);
    ship_frontend_texture(draw, front->textures[65], 27, 185, 0, 2);
    ship_frontend_texture(draw, front->textures[217], 83, 185, 0, 2);
    if (++front->splash_blink[0] >= 13) {
        front->splash_blink[0] = 0;
        front->splash_blink[1] ^= 1;
    }
    if (front->splash_blink[1])
        ship_frontend_texture(draw, front->textures[66], 17, 185, 0, 2);
}

/* 800d4d04's title and enabled rows (8010f3cc). */
static void frontend_rows(ShipGame *game, ShipExtendedTextRenderer *text)
{
    const ShipFrontendRuntime *front = &game->frontend;
    const ShipFrontendMenuPage *page = &front->pages[front->screen];
    ship_text_extended_string(text, page->title + 3, (int16_t)ship_asset_u16(page->title + 0x20),
        (int16_t)ship_asset_u16(page->title + 0x22), 16, 11, game->text_shade);
    const int16_t count = (int16_t)ship_asset_u16(page->title + 0x42);
    assert(count <= 16);
    int16_t y = (int16_t)ship_asset_u16(page->items[0].retained + 0xda);
    for (int16_t i = 0; i < count; ++i) {
        const ShipFrontendMenuItem *item = &page->items[i];
        if (!item->enabled) continue;
        const int16_t font = (int16_t)ship_asset_u16(item->retained + 0x32);
        int32_t color = i == page->selected ? 11 : 10;
        if (font == 8) color = i == page->selected ? 7 : 8;
        const int x = (int16_t)ship_asset_u16(item->retained + 0xd8);
        const int height = font == 8 ? 10 : front->screen == 3 && count > 9 ? 16 : 18;
        const int width = ship_text_extended_string(text, item->retained, x, y, font, color, game->text_shade);
        if (front->screen != 36 && !front->save_confirm)
            ship_menu_target(front->screen + 1, i, x - 6, y, width > 100 ? width + 12 : 112, height);
        y += height;
    }
}

/* 800c60f4: screen 31's rows (title color 11). Each of the two vibration
 * rows is followed by its state, message 46 (off) or 47 (on) by MainFeLoop's
 * card byte 0x113 + row. */
static void frontend_vibration(ShipGame *game, ShipExtendedTextRenderer *text)
{
    const ShipFrontendRuntime *front = &game->frontend;
    const ShipFrontendMenuPage *page = &front->pages[front->screen];
    ship_text_extended_string(text, page->title + 3, (int16_t)ship_asset_u16(page->title + 0x20),
        (int16_t)ship_asset_u16(page->title + 0x22), 16, 11, game->text_shade);
    const int16_t count = (int16_t)ship_asset_u16(page->title + 0x42);
    assert(count <= 16);
    int32_t y = (int16_t)ship_asset_u16(page->items[0].retained + 0xda);
    for (int16_t i = 0; i < count; ++i) {
        const ShipFrontendMenuItem *item = &page->items[i];
        if (!item->enabled) continue;
        const int16_t font = (int16_t)ship_asset_u16(item->retained + 0x32);
        int32_t color = i == page->selected ? 11 : 10;
        if (font == 8) color = i == page->selected ? 7 : 8;
        const int32_t x = (int16_t)ship_asset_u16(item->retained + 0xd8);
        const int32_t width = ship_text_extended_string(text, item->retained, x, y, font, color, game->text_shade);
        if (i < 2)
            ship_text_extended_string(text, frontend_message(game, front->card[0x113 + i] ? 47 : 46),
                                      x + 2 + width, y, font, color, game->text_shade);
        y += font == 8 ? 10 : 18;
    }
}

/* One 800c9c98 row: `label`'s text, font and x at row `row`'s y, then the
 * value; the row whose index is `colors` draws in 6/7, others in 8/8. */
static void setup_row(ShipGame *game, ShipExtendedTextRenderer *text, int16_t label, int16_t row,
                      int16_t colors, int16_t gap, const void *value)
{
    const ShipFrontendMenuPage *page = &game->frontend.pages[game->frontend.screen];
    const uint8_t *item = page->items[label].retained;
    const bool selected = page->selected == colors;
    const int16_t y = (int16_t)ship_asset_u16(page->items[row].retained + 0xda);
    const int16_t font = (int16_t)ship_asset_u16(item + 0x32);
    int16_t x = (int16_t)ship_asset_u16(item + 0xd8);
    x = (int16_t)(x + gap + ship_text_extended_string(text, item, x, y, font, selected ? 6 : 8, game->text_shade));
    if (value) ship_text_extended_string(text, value, x, y, font, selected ? 7 : 8, game->text_shade);
    ship_menu_target(game->frontend.screen + 1, colors, (int16_t)ship_asset_u16(item + 0xd8) - 6,
                     y, 330, 10);
}

/* 800c9c98: screen 12's game setup, the card's values after their labels.
 * Disabled rows are skipped and later rows move up. */
static void frontend_game_setup(ShipGame *game, ShipExtendedTextRenderer *text)
{
    const ShipFrontendRuntime *front = &game->frontend;
    const ShipFrontendMenuPage *page = &front->pages[front->screen];
    const uint8_t *card = front->card;
    ship_text_extended_string(text, page->title + 3, (int16_t)ship_asset_u16(page->title + 0x20),
        (int16_t)ship_asset_u16(page->title + 0x22), 16, 11, game->text_shade);
    setup_row(game, text, 0, 0, 0, 2, card[7] < 3 ? frontend_message(game, 43 + card[7]) : NULL);
    int16_t row = 1;
    if (page->items[1].enabled) {
        const char *grid = card[0x111] == 4 ? "4" : card[0x111] == 8 ? "8" : card[0x111] == 12 ? "12" : NULL;
        setup_row(game, text, 1, 1, 1, 2, card[0x111] == 1 ? frontend_message(game, 46) : (const void *)grid);
        ++row;
    }
    if (page->items[2].enabled) {
        setup_row(game, text, 2, row, 2, 2, frontend_message(game, card[5] ? 47 : 48));
        ++row;
    }
    if (page->items[3].enabled) {
        setup_row(game, text, 3, row, 3, 2, frontend_message(game, card[0x112] ? 49 : 50));
        ++row;
    }
    char name[32];
    snprintf(name, sizeof name, "[%s] ", (const char *)card + 0xa0);
    setup_row(game, text, 4, row++, 4, 0, name);
    if (page->items[5].enabled) {
        snprintf(name, sizeof name, "[%s]", (const char *)card + 0xa9);
        setup_row(game, text, 5, row++, 5, 0, name);
    }
    if (page->items[6].enabled) {
        setup_row(game, text, 6, row, 6, 2, frontend_message(game, card[0x115] ? 49 : 50));
        ++row;
    }
    setup_row(game, text, 7, row, 7, 0, NULL);
}

/* 800c96f0: the legacy player-count screen. Live menus put these figures
 * beside the solo/split lists instead. */
static void frontend_player_count(ShipGame *game, ShipFrontendDraw *draw, ShipExtendedTextRenderer *text)
{
    const ShipFrontendRuntime *front = &game->frontend;
    const bool two = front->pages[2].selected == 1;
    ship_frontend_texture(draw, front->textures[3], 26, 43, 0, 0);
    ship_frontend_texture(draw, front->textures[two ? 3 : 4], 56, 43, 0, 0);
    ship_text_extended_string(text, (const uint8_t *)"NUMBER OF PLAYERS", 28, 83, 16, 10, game->text_shade);
    if (!(front->connected & 1)) return;
    const int one_width = ship_text_extended_string(text, two ? (const uint8_t *)"1" : frontend_message(game, 54),
                                                    28, 101, 16, two ? 10 : 11, game->text_shade);
    const int slash_x = 28 + one_width;
    const int slash_width = ship_text_extended_string(text, (const uint8_t *)"/", slash_x, 101, 16, 10, game->text_shade);
    const int two_x = slash_x + slash_width;
    const int two_width = ship_text_extended_string(text, two ? frontend_message(game, 55) : (const uint8_t *)"2",
                                                    two_x, 101, 16, two ? 11 : 10, game->text_shade);
    ship_menu_target(3, 0, 28, 101, one_width, 18);
    ship_menu_target(3, 1, two_x, 101, two_width, 18);
}

/* 800c71d4: the configured Eliminator target next to its retail label. */
static void frontend_eliminator(ShipGame *game, ShipExtendedTextRenderer *text)
{
    const ShipFrontendMenuItem *item = &game->frontend.pages[26].items[0];
    const int x = (int16_t)ship_asset_u16(item->retained + 0xd8);
    const int y = (int16_t)ship_asset_u16(item->retained + 0xda);
    const int font = (int16_t)ship_asset_u16(item->retained + 0x32);
    const int shade = game->text_shade;
    const int label = ship_text_extended_string(text, item->retained, x, y, font, 10, shade);
    char value[16];
    snprintf(value, sizeof value, "[%d]", item->value);
    const int number = ship_text_extended_string(text, (const uint8_t *)value, x + label + 10, y, font, 11, shade);
    ship_menu_target(27, 0, x, y, label + 10 + number, 18);
}

/* 800c787c: the page's subtitle (title +0x24 at +0x3e/+0x40, font 16 color
 * 10) over a black rule from (28,83) to (484,83). */
static void frontend_subtitle(ShipGame *game, ShipExtendedTextRenderer *text, int16_t rule_y)
{
    const ShipFrontendMenuPage *page = &game->frontend.pages[game->frontend.screen];
    ship_text_extended_string(text, page->title + 0x24, (int16_t)ship_asset_u16(page->title + 0x3e),
        (int16_t)ship_asset_u16(page->title + 0x40), 16, 10, game->text_shade);
    const int16_t rule[2][2] = {{28, rule_y}, {484, rule_y}};
    ship_effect_flat_line(&game->renderer, rule, 0, (CVECTOR){0, 0, 0, 0}, 0);
}

/* 80117db4: a legend through 8010ffa0, with the analog pad's buttons. */
static int32_t frontend_button(ShipGame *game, ShipExtendedTextRenderer *text, const char *legend,
                               int32_t x, int32_t y, int32_t button)
{
    const ShipFrontendRuntime *front = &game->frontend;
    const int secondary = ship_frontend_return(2, front->screen, front->pages[13].selected,
                                               front->pages[12].selected) != 0;
    if (front->pads[secondary].type == 0x2300) {
        static const int32_t analog[4] = {9, 10, 11, 8};
        if (button >= 0 && button < 4) button = analog[button];
    }
    return ship_text_extended_button(text, game->fonts.layouts.widths[2], (const uint8_t *)legend,
                                     x, y, button, 8, game->text_shade);
}

/* 800c7908: hint, confirm/cancel legends and the panel frame. The
 * no-controller prompts (messages 174/175) are not drawn natively: instant
 * native loading reaches the first frame before any pad poll. */
static void frontend_legend(ShipGame *game, ShipFrontendDraw *draw, ShipExtendedTextRenderer *text)
{
    ShipFrontendRuntime *front = &game->frontend;
    ShipFrontendMenuPage *pages = front->pages;
    const uint8_t *const *messages = (const uint8_t *const *)game->language.strings;
    const int32_t screen = front->screen;
    /* Remappable menu controls invalidate retail's fixed SELECT/RETURN legends. */
    bool frame = true, confirm = !(game->port_settings.values.input_devices & LINK_INPUT_MAPPINGS);
    bool cancel = confirm;
    int32_t hint = -1, y = 222;
    switch (screen) {
    case 0: frame = false; confirm = cancel = false; break;
    case 1:
        frame = false; cancel = false;
        ship_text_extended_string(text, messages[191], 24, 213, 8, 8, game->text_shade);
        break;
    case 2: hint = 82; cancel = false; break;
    case SHIP_FRONTEND_SPLIT_MENU:
        if (!link_player_menu(game->port_settings.values.input_devices)) goto menu_options;
        /* fall through */
    case SHIP_FRONTEND_SINGLE_MENU:
        cancel = screen != SHIP_FRONTEND_SINGLE_MENU && cancel;
        if (screen == SHIP_FRONTEND_SINGLE_MENU)
            ship_frontend_texture(draw, front->textures[191], 28, 236, 0, 10);
        if (!(game->port_settings.values.flags & LINK_SETTINGS_GAME_MENU)) goto menu_options;
        if (game->music_track >= 2) {
            char song[sizeof(ShipMusicTags) + 4];
            ship_game_music_song(game, game->music_track, song, sizeof song, false);
            if (song[0])
                ship_text_side_marquee(text, (const uint8_t *)song, 107, 490, 213, 8,
                                       game->text_shade, (uint32_t)front->clock / 20u);
        }
        break;
    case 4: hint = 75; break;
    case 5: case 32: hint = 76; break;
    case 6: hint = 77; break;
    case 7: hint = 78; break;
    case 10: y = 213; break;
    case 16: hint = 80; break;
    case 17: hint = 81; break;
    case 18: hint = 79; break;
    case 19: hint = 83; cancel = false; break;
    case 28: case 29: hint = 180; confirm = false; break;
    case 30: confirm = cancel = false; break;
    case 37: hint = 299; confirm = cancel = false; break;
    case 22: return;
    case 15: case 24: case 25: case 34: case 42:
        frontend_undrawn("legend", screen);
    default:
    menu_options: {
        const bool categorized_root = screen == 11 &&
            (game->port_settings.values.flags & LINK_SETTINGS_CATEGORIES) && !game->port_settings.open;
        if (!categorized_root && !(screen == 11 && game->port_settings.open)) {
            const uint16_t flags = ship_asset_u16(pages[screen].title + 2);
            hint = (flags & 6) == 2 ? 83 : (flags & 14) == 4 ? 84 : 85;
        }
        break;
    }
    }
    if (hint >= 0) ship_text_extended_string(text, messages[hint], 107, 213, 8, 8, game->text_shade);
    if (screen == 11 && game->port_settings.open) ship_port_settings_hint(game, text, false, 107, 213, 8);
    char legend[128];
    const int32_t x = screen == 1 ? 28 : 111;
    int16_t advance = 0;
    if (confirm) {
        snprintf(legend, sizeof legend, "%s %s", messages[42], messages[69]);
        advance = (int16_t)frontend_button(game, text, legend, x, y, 1);
    }
    if (cancel) {
        snprintf(legend, sizeof legend, "%s %s", messages[42], messages[70]);
        frontend_button(game, text, legend, advance + 111, y, 0);
    }

    if (screen >= 8 && screen <= 10) ship_frontend_texture(draw, front->textures[189], 28, 236, 0, 10);
    if (screen == 26 || (screen == 4 && pages[3].selected == 6 && pages[39].selected == 1))
        ship_frontend_texture(draw, front->textures[190], 28, 236, 0, 10);
    if (screen == 4) {
        const int16_t mode = pages[3].selected, option = pages[39].selected;
        if (((mode == 5 || (mode == 6 && option == 3)) && race_link_mode == 2) ||
            (pages[40].selected == 3 && race_link_mode == 0))
            ship_frontend_texture(draw, front->textures[192], 28, 236, 0, 10);
        if (mode == 0) ship_frontend_texture(draw, front->textures[193], 28, 236, 0, 10);
        if (mode == 3) ship_frontend_texture(draw, front->textures[194], 28, 236, 0, 10);
    }
    if (screen == 33) {
        ship_asset_put16(pages[22].title + 0x4a, 33);
        front->replay_names[0][0] = front->replay_names[1][0] = 0;
        front->replay_state = 0;
    } else if (screen == 20) ship_asset_put16(pages[22].title + 0x4a, 22);
    if (screen == 33 || screen == 24 || screen == 25 || (screen == 4 && pages[3].selected == 1))
        ship_frontend_texture(draw, front->textures[195], 28, 236, 0, 10);
    if (frame) {
        ship_frontend_texture(draw, front->textures[9], 12, 213, 0, 10);
        ship_frontend_texture(draw, front->textures[10], 108, 235, 0, 10);
        ship_frontend_texture(draw, front->textures[11], 28, 242, 0, 8);
        ship_frontend_texture(draw, front->textures[12], 108, 242, 0, 9);
        static const int16_t line[2][2] = {{107, 213}, {107, 228}};
        ship_effect_flat_line(&game->renderer, line, 0, (CVECTOR){0, 0, 0, 0}, 0);
    }
}

/* 800d3890: credit page ATTRACT_PHASE - 5 from the 8017ed88 lines, under
 * message 255 and a dotted rule. Each page is {first line, count, first
 * highlighted row}: rows before it use color 7, the rest color 9. */
static void frontend_credit_roll(ShipGame *game, ShipFrontendDraw *draw, ShipExtendedTextRenderer *text)
{
    static const uint8_t pages[28][3] = {
        {0, 2, 1}, {2, 2, 1}, {4, 2, 1}, {6, 2, 1}, {8, 2, 1}, {10, 2, 1}, {12, 2, 1},
        {14, 2, 1}, {16, 2, 1}, {18, 2, 1}, {20, 2, 1}, {22, 2, 1}, {24, 2, 1}, {26, 2, 1},
        {28, 2, 1}, {30, 2, 1}, {32, 2, 1}, {34, 2, 1}, {36, 4, 1}, {40, 4, 1}, {44, 3, 0},
        {47, 8, 1}, {55, 2, 1}, {57, 7, 1}, {64, 8, 1}, {72, 6, 1}, {78, 7, 1}, {85, 7, 1},
    };
    ShipFrontendRuntime *front = &game->frontend;
    const int32_t page = front->attract_phase - 5;
    frontend_string(game, text, frontend_message(game, 255), 28, 27, 2);
    for (int32_t i = 0; i < 7; ++i) ship_frontend_texture(draw, front->textures[2], (int16_t)(i * 30 + 26), 62, 0, 0);
    for (int32_t i = 0; i < 10; ++i) ship_frontend_texture(draw, front->textures[2], (int16_t)(i * 30 + 26), 98, 0, 0);
    ship_frontend_texture(draw, front->textures[196], 327, 106, 0, 0);
    if (front->scene_flags < 4 && page < 28) return;
    if (page > 28) abort();
    /* Page 28 is three blank rows (800e0a80's " ", whose styles retail
     * leaves to the caller's stack: a space draws nothing) and line 93. */
    const uint8_t *lines[8];
    int32_t count, highlight;
    if (page == 28) {
        static const uint8_t blank[] = " ";
        lines[0] = lines[1] = lines[2] = blank;
        lines[3] = front->lines[93];
        count = 4;
        highlight = 3;
    } else {
        count = pages[page][1];
        highlight = pages[page][2];
        for (int32_t i = 0; i < count; ++i) lines[i] = front->lines[pages[page][0] + i];
    }
    for (int32_t i = 0; i < count; ++i) {
        if (!lines[i]) abort();
        ship_text_extended_string(text, lines[i], 28, 141 + i * 8, 9, i < highlight ? 7 : 9, game->text_shade);
    }
}

/* 800d5988: screen 37's attract pages. Phases 1..4 copy the NFE design
 * credits (800e0b00..800e0b84) into 64-byte rows; later phases roll the
 * credits (800d3890). Nothing draws before the fourth idle tick. */
static void frontend_attract(ShipGame *game, ShipFrontendDraw *draw, ShipExtendedTextRenderer *text)
{
    static const char *const credits[4][4] = {
        {"WIPEOUT THREE", "LOGO"},
        {"TEXT READS", "LEFT TO RIGHT"},
        {"FONT:", "F500 [ANG-U-LAR]", "DESIGN: MITDR", "SOYO/UK"},
        {"IMPLEMENTATION:", "MITDR VS", "LEEDS R+D"},
    };
    const ShipFrontendRuntime *front = &game->frontend;
    const uint8_t phase = front->attract_phase;
    if (front->scene_flags < 4 && phase < 5) return;
    if (phase >= 5) {
        frontend_credit_roll(game, draw, text);
        return;
    }
    if (phase < 1) return;
    for (int32_t i = 0; i < 4 && credits[phase - 1][i]; ++i)
        frontend_string(game, text, credits[phase - 1][i], 28, i * 19 + 27, 2);
}

static void frontend_save_slots(ShipGame *game, ShipExtendedTextRenderer *text, const char *title,
                                size_t count, size_t selected, size_t focus, const ShipTrialFile *trials)
{
    ship_text_extended_string(text, (const uint8_t *)title, 28, 64, 16, 11, game->text_shade);
    static const int16_t rule[2][2] = {{28, 83}, {484, 83}};
    ship_effect_flat_line(&game->renderer, rule, 0, (CVECTOR){0, 0, 0, 0}, 0);
    enum { FIRST_SLOT_X = 41, MORE_X = 467, SLOT_PADDING = 4 };
    int digit_advance = 1;
    for (uint8_t digit = '0'; digit <= '9'; ++digit) {
        const int advance = text->base.fonts[2][ship_text_code(digit, 0, 0)].width + 1;
        if (advance > digit_advance) digit_advance = advance;
    }
    int slot_width = digit_advance + SLOT_PADDING;
    for (size_t n = count; n >= 10; n /= 10) slot_width += digit_advance;
    const size_t visible = (MORE_X - FIRST_SLOT_X) / slot_width;
    const size_t first = focus / visible * visible;
    const size_t end = count - first > visible ? first + visible : count;
    if (first) ship_text_extended_string(text, (const uint8_t *)"...", 27, 99, 8, 7, game->text_shade);
    if (end < count) ship_text_extended_string(text, (const uint8_t *)"...", MORE_X, 99, 8, 7, game->text_shade);
    for (size_t i = first; i < end; ++i) {
        const bool detached = trials && trials[i].detached;
        const int color = i == selected ? (detached ? SHIP_TEXT_SIDE_AMBER : 7) :
                                         (detached ? SHIP_TEXT_SIDE_AMBER_DARK : 8);
        char number[24];
        snprintf(number, sizeof number, "%zu", i + 1);
        ship_text_extended_string(text, (const uint8_t *)number, FIRST_SLOT_X + slot_width * (int)(i - first),
                                  99, 8, color, game->text_shade);
    }
    ship_text_extended_string(text, (const uint8_t *)"[EXIT]", 40, 110, 8, selected == count ? 7 : 8, game->text_shade);
}

static void frontend_menu_hint(ShipGame *game, ShipExtendedTextRenderer *text, LinkMenuAction action,
                               const char *verb, int x, int y)
{
    const char (*labels)[LINK_INPUT_LABEL] = game->port_settings.input_menu.map_labels[LINK_MAP_MENU][action];
    if (!labels[0][0] && !labels[1][0]) return;
    char line[96];
    const char *pad = labels[1];
    const int button = ship_text_face_button(pad);
    if (button >= 0) {
        if (labels[0][0]) {
            snprintf(line, sizeof line, "[%.19s] OR ", labels[0]);
            x += ship_text_extended_string(text, (const uint8_t *)line, x, y, 8, 7, game->text_shade) + 5;
        }
        ship_text_extended_button(text, game->fonts.layouts.widths[2], (const uint8_t *)verb,
                                  x, y, button, 7, game->text_shade);
        return;
    }
    if (labels[0][0] && pad[0])
        snprintf(line, sizeof line, "[%.19s] OR [%.19s] %s", labels[0], pad, verb);
    else snprintf(line, sizeof line, "[%.19s] %s", labels[0][0] ? labels[0] : pad, verb);
    ship_text_extended_string(text, (const uint8_t *)line, x, y, 8, 7, game->text_shade);
}

static void frontend_player_mode(ShipGame *game, ShipFrontendDraw *draw, ShipExtendedTextRenderer *text)
{
    const ShipFrontendRuntime *front = &game->frontend;
    const bool split = front->screen == SHIP_FRONTEND_SPLIT_MENU;
    ship_frontend_texture(draw, front->textures[3], 390, 43, 0, 0);
    ship_frontend_texture(draw, front->textures[split ? 3 : 4], 420, 43, 0, 0);
    if (split) {
        char pilots[sizeof game->entry.local_p1_name + sizeof game->entry.local_p2_name + 2];
        snprintf(pilots, sizeof pilots, "%s / %s", game->entry.local_p1_name, game->entry.local_p2_name);
        ship_text_extended_string(text, (const uint8_t *)pilots, 326, 92, 8, 7, game->text_shade);
    }
}

static void frontend_save_controls(ShipGame *game, ShipExtendedTextRenderer *text)
{
    frontend_menu_hint(game, text, LINK_MENU_CONFIRM, "SELECT", 40, 226);
    frontend_menu_hint(game, text, LINK_MENU_BACK, "BACK", 40, 239);
}

static void frontend_save_delete(ShipGame *game, ShipExtendedTextRenderer *text, unsigned choice, const char *prompt)
{
    if (choice) {
        ship_text_extended_string(text, (const uint8_t *)prompt, 40, 196, 8, 7, game->text_shade);
        ship_text_extended_string(text, (const uint8_t *)"[NO]", 40, 209, 8,
            choice == SHIP_TRIAL_DELETE_NO ? 7 : 8, game->text_shade);
        ship_text_extended_string(text, (const uint8_t *)"[YES]", 98, 209, 8,
            choice == SHIP_TRIAL_DELETE_YES ? 7 : 8, game->text_shade);
    } else {
        frontend_menu_hint(game, text, LINK_MENU_DELETE, "TO DELETE", 40, 209);
    }
}

static void frontend_recordings(ShipGame *game, ShipExtendedTextRenderer *text)
{
    const ShipRecordingBrowser *browser = &game->frontend.recordings;
    frontend_save_slots(game, text, "PLAY RECORDING", browser->count, browser->selected, browser->focus, NULL);
    if (browser->selected < browser->count) {
        const ShipRecordingFile *file = &browser->files[browser->selected];
        static const char *const modes[] = {
            [LINK_RACE_SINGLE] = "SINGLE RACE", [LINK_RACE_TRIAL] = "TIME TRIAL",
            [LINK_RACE_TOURNAMENT] = "TOURNAMENT", [LINK_RACE_CHALLENGE] = "CHALLENGE",
        };
        const ShipExecutableData *exe = &game->executable;
        const char (*tracks)[8][64] = (const char (*)[8][64])ship_executable_at(exe, 0x801749f8, 3 * 8 * 64);
        const char (*teams)[64] = (const char (*)[64])ship_executable_at(exe, 0x80175378, 8 * 64);
        const char (*classes)[8] = (const char (*)[8])ship_executable_at(exe, 0x801749b8, 4 * 8);
        const bool split = file->team[1] != LINK_RACE_NO_TEAM;
        const char *mode = split && file->mode == LINK_RACE_SINGLE ? "TWO PLAYER" : modes[file->mode];
        int family = 0;
        const int track = file->track - 1;
        int course = ship_challenge_class(track, &family);
        if (family == 1) {
            /* The Wipeout name table follows picker order, not circuit IDs. */
            for (course = 0; ship_challenge_track(course, family) != track; ++course) {}
        }
        char line[144], date[24] = "";
        struct tm *local = localtime(&file->modified);
        if (local) strftime(date, sizeof date, "%Y-%m-%d  %H:%M:%S", local);
        snprintf(line, sizeof line, "[%zu] %s  %s", browser->selected + 1, mode, date);
        ship_text_extended_string(text, (const uint8_t *)line, 40, 136, 8, 7, game->text_shade);
        snprintf(line, sizeof line, "%s : %.8s : %.64s", frontend_message(game, file->league == LINK_RACE_PROTOTYPE ?
                 222 : 326 - file->league), classes[file->speed], tracks[family][course]);
        ship_text_extended_string(text, (const uint8_t *)line, 58, 149, 8, 7, game->text_shade);
        snprintf(line, sizeof line, "%.64s%s%.64s", teams[ship_challenge_craft_order(file->team[0])],
                 split ? " / " : "", split ? teams[ship_challenge_craft_order(file->team[1])] : "");
        ship_text_extended_string(text, (const uint8_t *)line, 58, 162, 8, 7, game->text_shade);
        frontend_save_delete(game, text, browser->delete_choice, "DELETE THIS RECORDING?");
    }
    const char *notice = browser->notice ? browser->notice : browser->count ? NULL : "NO SAVED RECORDINGS";
    if (notice) ship_text_extended_string(text, (const uint8_t *)notice, 40, 182, 8, 7, game->text_shade);
    frontend_save_controls(game, text);
}

void ship_game_frontend_prepare_input(ShipGame *game)
{
    ShipFrontendRuntime *front = &game->frontend;
    ShipFrontendMenuPage *pages = front->pages;
    if (front->screen == 2 && (front->connected & 3) == 1) {
        pages[2].selected = 0;
        front->screen = SHIP_FRONTEND_SINGLE_MENU;
    }
    const int32_t screen = front->screen;
    ShipFrontendMenuPage *page = &pages[screen];
    const LinkSettings *settings = &game->port_settings.values;
    if (screen == 3 && (settings->flags & LINK_SETTINGS_FAST_MENU))
        page->items[6].enabled = (front->connected & 3) == 3;
    if (screen == 11) {
        const bool available = (settings->flags & LINK_SETTINGS_ENABLED) && !(settings->flags & LINK_SETTINGS_CATEGORIES);
        ShipFrontendMenuItem *port = &page->items[SHIP_PORT_SETTINGS_FRONT_ROW];
        ShipFrontendMenuItem *exit = port + 1;
        const bool inserted = ship_asset_u16(page->title + 0x42) == SHIP_PORT_SETTINGS_FRONT_ROW + 2;
        if (available && !inserted) {
            *exit = *port;
            strcpy((char *)port->retained, SHIP_PORT_SETTINGS_TITLE);
        } else if (!available && inserted) {
            *port = *exit;
        }
        exit->enabled = available;
        ship_asset_put16(page->title + 0x42, SHIP_PORT_SETTINGS_FRONT_ROW + 1 + available);
    }
    const int16_t count = (int16_t)ship_asset_u16(page->title + 0x42);
    while (page->selected > 0 && !page->items[page->selected].enabled) --page->selected;
    if (!page->selected)
        while (page->selected < count && !page->items[page->selected].enabled) ++page->selected;
}

/* 800d4d04 without the serial-link header (native local play has no link). */
void ship_game_frontend_draw(ShipGame *game)
{
    if (ship_scene_on) ship_scene_ui();
    ShipFrontendRuntime *front = &game->frontend;
    ShipFrontendMenuPage *pages = front->pages;
    ship_game_frontend_prepare_input(game);
    const int32_t screen = front->screen;
    if (++front->link_blink[0] >= 13) {
        front->link_blink[0] = 0;
        front->link_blink[1] ^= 1;
    }

    ShipFrontendDraw draw = {
        .renderer = &game->renderer, .slots = front->packets,
        .textures = (const QuadTextureResource *const *)front->textures,
        .depth = &front->fade, .buffer = (unsigned)game->frame.index,
    };
    ShipExtendedTextRenderer *text = &game->fonts.renderer;
    text->base.next = game->text_packets + game->frame.primitive_base;
    text->base.head = game->renderer.ot;
    game->frame.menu_pending.menu.view = 0;
    const int update = game->port_settings.update;
    if (update && screen != 1) {
        char offer[48];
        const char *title = "CHECKING FOR UPDATES";
        if (update > 0) {
            snprintf(offer, sizeof offer, "INSTALL V%d AND RESTART?", update);
            title = offer;
        } else if (update == UPDATE_CONSENT) title = "CHECK FOR UPDATES ON STARTUP?";
        else if (update == UPDATE_INSTALLING) title = "INSTALLING UPDATE";
        else if (update == UPDATE_FAILED) title = "UPDATE FAILED";
        frontend_string(game, text, title, 28, 62, 2);
        if (update == UPDATE_CONSENT || update > 0) {
            ship_text_extended_string(text, game->language.strings[0xd0], 40, 110, 8, front->update_yes ? 8 : 7, game->text_shade);
            ship_text_extended_string(text, game->language.strings[0xcf], 40, 124, 8, front->update_yes ? 7 : 8, game->text_shade);
            ship_menu_target(SHIP_MENU_UPDATE, 0, 32, 109, 100, 13);
            ship_menu_target(SHIP_MENU_UPDATE, 1, 32, 123, 100, 13);
        } else if (update == UPDATE_FAILED) {
            frontend_string(game, text, "CONTINUE", 40, 110, 2);
            ship_menu_target(SHIP_MENU_UPDATE, 0, 32, 109, 100, 13);
        }
        game->frame.primitive_count = (int32_t)(text->base.next - game->text_packets) - game->frame.primitive_base;
        return;
    }
    if (front->recordings.open) {
        frontend_recordings(game, text);
        game->frame.primitive_count = (int32_t)(text->base.next - game->text_packets) - game->frame.primitive_base;
        return;
    }
    if (front->quit_prompt != SHIP_QUIT_CLOSED) {
        frontend_string(game, text, "QUIT GAME", 28, 62, 2);
        const int no = front->quit_prompt == SHIP_QUIT_NO ? 7 : 8;
        const int yes = front->quit_prompt == SHIP_QUIT_YES ? 7 : 8;
        ship_text_extended_string(text, game->language.strings[0xd0], 40, 110, 8, no, game->text_shade);
        ship_text_extended_string(text, game->language.strings[0xcf], 40, 124, 8, yes, game->text_shade);
        ship_menu_target(SHIP_MENU_QUIT, 0, 32, 109, 100, 13);
        ship_menu_target(SHIP_MENU_QUIT, 1, 32, 123, 100, 13);
        frontend_menu_hint(game, text, LINK_MENU_CONFIRM, "CONFIRM", 40, 222);
        frontend_menu_hint(game, text, LINK_MENU_BACK, "CANCEL", 40, 235);
        game->frame.primitive_count = (int32_t)(text->base.next - game->text_packets) - game->frame.primitive_base;
        return;
    }
    const ShipPortSettings *settings = &game->port_settings;
    const bool categories = (settings->values.flags & LINK_SETTINGS_CATEGORIES) != 0;
    const bool player_menu = link_player_menu(settings->values.input_devices);
    if (screen == 11 && (categories || settings->open)) {
        const ShipSettingsPage section = categories
            ? (settings->open ? settings->page : SHIP_SETTINGS_OPTIONS) : SHIP_SETTINGS_LEGACY;
        /* The full Video list starts at 84. Raise its title and divider together. */
        frontend_subtitle(game, text, section == SHIP_SETTINGS_VIDEO && settings->values.video_preset ? 81 : 83);
        ship_port_settings_draw(game, section, text, NULL);
        frontend_legend(game, &draw, text);
        game->frame.primitive_count = (int32_t)(text->base.next - game->text_packets) - game->frame.primitive_base;
        return;
    }
    if (screen == 20) {
        static const char *const status[] = {
            [SHIP_SAVE_LOADED] = "Game loaded",
            [SHIP_SAVE_WRITTEN] = "Game saved",
            [SHIP_SAVE_MISSING] = "No saved game",
            [SHIP_SAVE_ERROR] = "Memory card operation failed",
        };
        const char *message = front->save_confirm ? "Overwrite saved game?" : status[front->save_status];
        if (message)
            ship_text_extended_string(text, (const uint8_t *)message, 40, 137, 8, 8, game->text_shade);
        if (front->save_confirm)
            frontend_menu_hint(game, text, LINK_MENU_CONFIRM, "TO OVERWRITE", 40, 150);
    }
    assert(!race_link_enabled);
    /* Two player game: a figure per player, the one choosing a team (screen
     * 6 for player one, 7 for player two) blinking.  DAT_801d3594 is
     * DAT_801d3544[20]. */
    if (pages[3].selected == 6 && screen != 3 && !(player_menu && screen == SHIP_FRONTEND_SPLIT_MENU)) {
        if (screen != 6 || front->link_blink[1])
            ship_frontend_texture(&draw, front->textures[20], 0x19c, 0x2c, 0, 8);
        /* 80110094, like 80105b78, takes the general packet cursor. */
        ShipTextRenderer basic = text->base;
        basic.next = (POLY_FT4 *)game->renderer.packets;
        ship_text_character(&basic, '/', 0x1ad, 0x30, 0xf);
        game->renderer.packets = (uint8_t *)basic.next;
        if (screen != 7 || front->link_blink[1])
            ship_frontend_texture(&draw, front->textures[20], 0x1c7, 0x2c, 0, 8);
    }
    if (screen == 32 || screen == 6 || screen == 7) {
        const int16_t vehicle = pages[4].selected;
        if (vehicle >= 0 && vehicle < 4)
            ship_frontend_texture(&draw, front->textures[0x47 + vehicle], 28, 236, 0, 10);
    }
    bool rows = true;
    if (screen == 3) {
        strcpy((char *)pages[22].title + 0x24, (const char *)game->language.strings[87]);
        pages[3].items[6].enabled = (front->connected & 3) == 3;
    } else if (screen == 37) rows = false;
    else if (screen == 1) {
        rows = false;
        frontend_language(game, &draw, text);
    } else if (screen == 4) {
        rows = false;
        frontend_class_page(game, &draw, text);
        if (pages[3].selected == 0 || (pages[40].selected == 0 && race_link_mode == 0))
            frontend_class_awards(game, &draw);
    } else switch (screen) {
    case 22: {
        rows = false;
        const ShipTrial *trial = &front->trial;
        frontend_save_slots(game, text, "TIME TRIAL LOAD", trial->count, trial->selected, trial->focus, trial->files);
        const ShipExecutableData *exe = &game->executable;
        const char (*tracks)[8][64] = (const char (*)[8][64])ship_executable_at(exe, 0x801749f8, 3 * 8 * 64);
        const char (*teams)[64] = (const char (*)[64])ship_executable_at(exe, 0x80175378, 8 * 64);
        const char (*classes)[8] = (const char (*)[8])ship_executable_at(exe, 0x801749b8, 4 * 8);
        if (trial->selected < trial->count) {
            const ShipTrialFile *file = &trial->files[trial->selected];
            const int color = file->detached ? SHIP_TEXT_SIDE_AMBER : 7;
            int family = 0;
            const int course = ship_challenge_class(file->track - 1, &family);
            const unsigned time = (unsigned)file->clock;
            char line[144];
            snprintf(line, sizeof line, "[%zu] %s : %.8s : %.64s", trial->selected + 1,
                     frontend_message(game, 326 - family), classes[file->speed], tracks[family][course]);
            ship_text_extended_string(text, (const uint8_t *)line, 40, 161, 8, color, game->text_shade);
            snprintf(line, sizeof line, "%.64s %u:%02u.%02u", teams[ship_challenge_craft_order(file->ship)],
                     time / 6000, time / 100 % 60, time % 100);
            ship_text_extended_string(text, (const uint8_t *)line, 58, 174, 8, color, game->text_shade);
            frontend_save_delete(game, text, trial->delete_choice, "DELETE THIS TRIAL FROM ALL STORAGE?");
        }
        const char *notice = trial->notice ? trial->notice : trial->count ? NULL : "NO SAVED TIME TRIALS";
        if (notice) ship_text_extended_string(text, (const uint8_t *)notice, 40, 189, 8, 7, game->text_shade);
        frontend_save_controls(game, text);
        break;
    }
    case 0: rows = false; frontend_start(game, &draw, text); break;
    case 5: {
        rows = false;
        frontend_track_page(game, &draw, text);
        const int16_t vehicle = pages[4].selected;
        if (vehicle >= 0 && vehicle < 4)
            ship_frontend_texture(&draw, front->textures[0x47 + vehicle], 28, 236, 0, 10);
        break;
    }
    case 6: case 7: rows = false; frontend_team_page(game, &draw, text); break;
    case 9: frontend_challenge_progress(game, &draw); break;
    case 10: rows = false; frontend_challenge_result(game, &draw, text); break;
    case 31: rows = false; frontend_vibration(game, text); break;
    case 28: case 29: rows = false; frontend_records(game, text); break;
    case 12: rows = false; frontend_game_setup(game, text); break;
    case 2: rows = false; frontend_player_count(game, &draw, text); break;
    case 26: rows = false; frontend_eliminator(game, text); break;
    case 16: case 17: case 18: case 19:
        frontend_undrawn("drawer", screen);
    case 24: case 25: frontend_undrawn("replay drawer", screen);
    case 13: ship_asset_put16(pages[14].title + 0x42, 10); break;
    default: break;
    }
    if ((screen >= 11 && screen <= 15) || screen == 16 || screen == 17 || screen == 18 || screen == 20 ||
        screen == 21 || screen == 23 || screen == 27 || screen == 28 || screen == 29 ||
        screen == 30 || screen == 31 || screen == 34 || screen == 35 || screen == 36 || screen == 42)
        frontend_subtitle(game, text, 83);
    if (screen == 33 && front->trial.notice)
        ship_text_extended_string(text, (const uint8_t *)front->trial.notice, 107, 195, 8, 7, game->text_shade);
    if (rows) frontend_rows(game, text);
    frontend_legend(game, &draw, text);
    if (player_menu && (screen == SHIP_FRONTEND_SINGLE_MENU || screen == SHIP_FRONTEND_SPLIT_MENU))
        frontend_player_mode(game, &draw, text);
    /* MainFeLoop's handler for the screen 800d4d04 drew. */
    if (screen == 37) frontend_attract(game, &draw, text);
    game->frame.primitive_count = (int32_t)(text->base.next - game->text_packets) - game->frame.primitive_base;
}
