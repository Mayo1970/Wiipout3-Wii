/* Game-code notice: src/game/UPSTREAM_NOTICE. */
#ifndef SHIP_GAME_PAUSE_MENU_H
#define SHIP_GAME_PAUSE_MENU_H
#include "frontend_race.h"
#include "progression.h"
#include "music_playlist.h"
#include "standings.h"
#include "port_settings.h"

typedef struct {
    ShipRaceMenu *race;
    ShipExtendedTextRenderer *extended;
    Ship *ships;
    const int32_t *wrecks;
    uint16_t speed;
    int32_t split, secondary, remote_primary;
    uint8_t link_status;
    const uint8_t *help, *cursor;
    int32_t clock, shade;
    const int32_t (*labels)[6];
    const int32_t *counts;
    uint8_t *initial;
    int32_t *option, *controller_frames, *dispatch, *statistics_page;
    unsigned track_count;
    void (*music_label)(const void *data, unsigned track, ShipMusicLabel kind, char *text, size_t size);
    bool (*music_choose)(void *data, const ShipMenuInput *);
    void *music_data;
    /* "ARTIST - TITLE" of the playing track under the choices, scrolled by
     * playing_fields; NULL or empty for none. */
    const char *playing;
    unsigned playing_fields;
    unsigned *music_folder, saved_music_folder;
    unsigned *music_extended, saved_music_extended;
    const PlayerProfile *profile;
    ChallengeResult *challenge;
    const ChallengeSettings (*settings)[4][8];
    ShipCourseMenu course;
    int16_t *challenge_slot, *challenge_group;
    int8_t *advance_race, *advance_challenge, *course_state; /* 80175ee4, 80175ee5, 80175f81 */
    uint8_t *remote_track;          /* 8018ad83: tallies[0x1f] */
    const char (*speed_names)[8];
    const char (*tracks)[8][64];
    const char (*teams)[64];
    uint16_t summary_texture;
    Standing *standings;
    int32_t *saved_scores;
    uint8_t *scores;
    const char (*pilot_names)[9];
    void (*autopilot)();
    ShipPortSettings *port_settings; /* NULL during retail comparisons */
    bool touch;
} ShipPauseMenu;
/* Retail 801280c8 / 8012850c / 80128cb0 / 8012995c / 8012a7d8. */
void ship_menu_controller(ShipPauseMenu *, int32_t index);
void ship_menu_options(ShipPauseMenu *);
int32_t ship_menu_choices(ShipPauseMenu *, int32_t menu);
void ship_menu_course_confirm(ShipPauseMenu *);
void ship_menu_pause(ShipPauseMenu *);
#endif
