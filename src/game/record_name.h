/* Game-code notice: src/game/UPSTREAM_NOTICE. */
#ifndef SHIP_GAME_RECORD_NAME_H
#define SHIP_GAME_RECORD_NAME_H
#include "frontend_state.h"
#include "menu_text.h"
#include "code_state.h"
#include "types/player_profile.h"
#include "race_flags.h"
#include "sound_spatial.h"
#include "text_input.h"

typedef struct {
    int32_t cursor, right, left;
} ShipNameRepeat;

typedef enum {
    SHIP_RECORD_CONTINUE, SHIP_RECORD_NAME, SHIP_RECORD_EDIT, SHIP_RECORD_EDIT_PAD,
} ShipRecordNameFocus;

typedef struct {
    const ShipMenuText *menu;
    const ShipMenuInput *input;
    Racer *racers;
    CodeState *entry;
    PlayerProfile *profile;
    RaceFlags *cheats;
    /* Optional: takes a finished name in place of ship_cheat_codes. */
    uint32_t (*code)(void *context, const uint8_t code[9], const uint8_t *const codes[15]);
    void *code_context;
    ShipNameRepeat *repeat;
    ShipRenderer *renderer;
    ShipSoundState *sound;
    const ShipSoundSpatial *spatial;
    const RosterEntry *setup;
    int32_t mode, last_character;
    const uint8_t *alphabet, *commit_alphabet;
    size_t alphabet_size, commit_size;
    const uint8_t *const *codes; /* fifteen readable strings, up to nine bytes */
    const char (*speed_names)[8];
    ShipTextInput *text; /* typed keys, or NULL for the controller alone */
    const char *default_name; /* nine-byte configured name; NULL for the retail editor */
    ShipRecordNameFocus focus;
    ShipExtendedTextRenderer *prompt; /* scenes 12/13 only: 8010f3cc's prompt */
    int32_t shade;
    bool movie_cheat; /* frontend-only action from the last commit */
} ShipRecordName;

/* 801006e4's placement and colors. Scenes 12/13 draw the prompt (message
 * 123) through 8010f3cc font 8, others through 80113bec in `scene`. */
typedef struct {
    int32_t x, y, prompt_y, selected_color, color, scene, prompt_color;
    bool allow_cancel;
} ShipNameField;

/* 80100f10, including its in-race editor/cheat paths. Player is 0..14;
 * racers/input share a live array (input count <=15). The entered name count
 * may extend through the three following byte arrays (indices 0..35);
 * reached alphabet indices must belong to their supplied spans.
 * Commit uses the original pending-byte order and clears only name bytes 0..7.
 * With `text`, typed characters append, Backspace erases and Enter commits;
 * keys the alphabet cannot show are dropped. Returns whether a name was
 * committed this call, which a pad confirm in the exit state also does. */
/* With `default_name`, Continue saves it as-is. Select the name row to
 * prefill the editor and enable typing. Back dismisses typing until the
 * name row regains focus, without changing the draft. */
bool ship_record_name(ShipRecordName *, int32_t player);
/* 801006e4 for `racer`, its input; player -1 is the frontend's. Uses
 * menu/input/racers/entry/profile/cheats/repeat/renderer/sound/alphabets/codes
 * (and `text`, `prompt`). Returns 1 when a name was committed and its codes
 * checked, 2 when cancelled, else 0. The frontend plays movies and flashes
 * after playback when the commit sets `movie_cheat`. */
int32_t ship_name_edit(ShipRecordName *, const Racer *racer, int32_t player, const ShipNameField *);
enum { SHIP_CHEAT_MOVIES = 1u << 13 };

/* 80100094's code check: `code` is a committed name (alphabet bytes, NUL
 * padded). Sets the matched codes' flags, prints their messages, applies the
 * standing unlocks to `profile` and returns the matched code bits. */
uint32_t ship_cheat_codes(const uint8_t code[9], const uint8_t *const codes[15],
                          RaceFlags *flags, PlayerProfile *profile);
/* The unlocks that the set flags give, written to `profile`. */
void ship_cheat_unlocks(const RaceFlags *flags, PlayerProfile *profile);
#endif
