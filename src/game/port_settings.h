#ifndef SHIP_PORT_SETTINGS_H
#define SHIP_PORT_SETTINGS_H

#include <stdbool.h>
#include "wipe/link.h"

/* The flat page is part of older native recordings' input contract. */
enum { SHIP_PORT_SETTINGS_FRONT_ROW = 7 };
#define SHIP_PORT_SETTINGS_TITLE "PORT SETTINGS"
#define SHIP_SETTINGS_MISC_TITLE "MISC SETUP"

typedef enum {
    SHIP_SETTINGS_LEGACY, SHIP_SETTINGS_OPTIONS, SHIP_SETTINGS_AUDIO, SHIP_SETTINGS_VIDEO,
    SHIP_SETTINGS_GAME, SHIP_SETTINGS_MISC, SHIP_SETTINGS_PAD_1, SHIP_SETTINGS_PAD_2, SHIP_SETTINGS_POSITION,
    SHIP_SETTINGS_NAME_1, SHIP_SETTINGS_NAME_2,
    SHIP_SETTINGS_KEYS_1, SHIP_SETTINGS_KEYS_2,
    SHIP_SETTINGS_CONTROLLERS, SHIP_SETTINGS_ACTION_PORT_1, SHIP_SETTINGS_ACTION_PORT_2,
    SHIP_SETTINGS_BIND_KEYS_1, SHIP_SETTINGS_BIND_KEYS_2,
    SHIP_SETTINGS_BIND_PAD_1, SHIP_SETTINGS_BIND_PAD_2, SHIP_SETTINGS_BIND_AXIS_1, SHIP_SETTINGS_BIND_AXIS_2,
    /* LINK_INPUT_MAPPINGS: in LINK_MAP_* order. */
    SHIP_SETTINGS_MAP_1, SHIP_SETTINGS_MAP_2, SHIP_SETTINGS_HOTKEYS, SHIP_SETTINGS_MENU_CONTROLS,
    SHIP_SETTINGS_CHEATS,
} ShipSettingsPage;
_Static_assert(SHIP_SETTINGS_MAP_1 + LINK_MAP_MENU == SHIP_SETTINGS_MENU_CONTROLS, "mapping pages follow LINK_MAP_*");

typedef enum {
    SHIP_SETTINGS_STAY, SHIP_SETTINGS_BACK, SHIP_SETTINGS_RECORDS, SHIP_SETTINGS_LOAD_SAVE,
    SHIP_SETTINGS_PLAY_MOVIES, /* play them and stay on the page */
    SHIP_SETTINGS_NAME_MOVIES, /* return from the editor and play the frontend movies */
} ShipSettingsAction;

typedef struct {
    LinkSettings values;
    LinkOriginal original;  /* the last ask's; taken once at startup */
    LinkOriginal kept;      /* as last reported; present 0 before startup */
    LinkAdapters adapters;  /* the window's GPU adapter list */
    uint32_t adapter_edit;  /* cycling requested this index, or LINK_ADAPTER_NONE */
    LinkKeyLabel key_label;
    unsigned key_button, key_command;
    LinkInputMenu input_menu;
    int32_t update;
    LinkInputCommand input_command;
    uint8_t music_source_status;
    LinkWiiOptions wii;
    bool wii_changed;
    LinkMusicPicker music_picker;
    uint8_t music_picker_revision;   /* the list and focus the marquee has run on */
    uint32_t music_picker_selected;
    unsigned music_picker_fields;
    unsigned music_scroll_fields;
    unsigned adapter_scroll_fields;
    uint8_t pad_preview, pad_preview_revision;
    bool pad_choosing, bind_yes, disc_confirm;
    uint8_t map_hold;      /* frames a mapping page's delete input has been held */
    unsigned map_scroll_fields;
    bool map_hold_release; /* a hold deleted: wait for release */
    unsigned row;
    unsigned option_row, game_row, video_row;
    ShipSettingsPage page;
    char name[9];
    unsigned name_length, name_character;
    bool name_exit;
    bool open, changed;
} ShipPortSettings;

static inline const char *ship_settings_controls_title(const ShipPortSettings *settings)
{
    return settings->wii.present || settings->values.input_devices & LINK_INPUT_CONTROL_SETUP ? "CONTROL SETUP" : "CONTROLLERS";
}

static inline bool ship_settings_name_editor(const ShipPortSettings *settings, ShipSettingsPage page)
{
    return (settings->values.flags & LINK_SETTINGS_NAME_EDITOR) &&
           (page == SHIP_SETTINGS_NAME_1 || page == SHIP_SETTINGS_NAME_2);
}

static inline bool ship_settings_action_page(ShipSettingsPage page)
{
    return page >= SHIP_SETTINGS_CONTROLLERS && page <= SHIP_SETTINGS_MENU_CONTROLS;
}

static inline ShipSettingsPage ship_settings_parent(ShipSettingsPage page)
{
    switch (page) {
    case SHIP_SETTINGS_KEYS_1: return SHIP_SETTINGS_PAD_1;
    case SHIP_SETTINGS_KEYS_2: return SHIP_SETTINGS_PAD_2;
    case SHIP_SETTINGS_BIND_KEYS_1: case SHIP_SETTINGS_BIND_PAD_1: case SHIP_SETTINGS_BIND_AXIS_1: return SHIP_SETTINGS_ACTION_PORT_1;
    case SHIP_SETTINGS_BIND_KEYS_2: case SHIP_SETTINGS_BIND_PAD_2: case SHIP_SETTINGS_BIND_AXIS_2: return SHIP_SETTINGS_ACTION_PORT_2;
    case SHIP_SETTINGS_ACTION_PORT_1: case SHIP_SETTINGS_ACTION_PORT_2:
    case SHIP_SETTINGS_HOTKEYS: case SHIP_SETTINGS_MENU_CONTROLS: return SHIP_SETTINGS_CONTROLLERS;
    case SHIP_SETTINGS_MAP_1: return SHIP_SETTINGS_ACTION_PORT_1;
    case SHIP_SETTINGS_MAP_2: return SHIP_SETTINGS_ACTION_PORT_2;
    case SHIP_SETTINGS_PAD_1: case SHIP_SETTINGS_PAD_2:
    case SHIP_SETTINGS_NAME_1: case SHIP_SETTINGS_NAME_2: return SHIP_SETTINGS_GAME;
    case SHIP_SETTINGS_POSITION: return SHIP_SETTINGS_VIDEO;
    default: return SHIP_SETTINGS_OPTIONS;
    }
}
#endif
