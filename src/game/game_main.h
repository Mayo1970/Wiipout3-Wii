/* Game entry: retail main 80116128 on one machine thread.
 * Game-code notice: src/game/UPSTREAM_NOTICE. */
#ifndef SHIP_GAME_MAIN_H
#define SHIP_GAME_MAIN_H
#include "controller_driver.h"
#include "display.h"
#include "executable_data.h"
#include "frame.h"
#include "frame_present.h"
#include "racer_runtime.h"
#include "loading_screen.h"
#include "game_race.h"
#include "frontend_race.h"
#include "sound_engine.h"
#include "sound_music.h"
#include "music_playlist.h"
#include "control_map.h"
#include "startup_assets.h"
#include "startup_services.h"
#include "text_resources.h"
#include "nfe_runtime.h"
#include "challenge_result.h"
#include "port_settings.h"
#include "text_input.h"
#include "motion_step.h"
#include "wipe/scene.h"

/* Retail temp heap 80010000..800e2d00 (its 80053dc8 prefix holds startup
 * data) is 844 KiB; retail main heap 801eebcc..801fec00 is 64 KiB. Native
 * records and packets are wider (a race's FT4 pools alone outgrow the retail
 * span) and native has no 2 MB map, so both are sized generously. The temp
 * heap's extra 128 KiB holds PAL 2X-8X's wider event ring (effects.h). */
enum {
    SHIP_GAME_TEMP_BYTES = 0x220000,
    SHIP_GAME_MAIN_BYTES = 0x400000,
};

typedef struct {
    /* Disc-backed files replace CdInit and the CD callbacks. */
    char root[1024];
    ShipFiles files;
    ShipDisc disc;
    ShipExecutableData executable;

    ShipDisplay display;
    ShipOrderingTag ot[2][1074];
    uint8_t packets[2][81920];
    ShipFrame frame;
    ShipFramePresentation presentation;
    ShipControllerPoll poll;
    ShipControllerDriver controller;
    ShipControlMap controls;
    bool immediate_race_input;
    int camera_stick[2][2];     /* per port, right and down, -128..127; 0 without camera control */
    float camera_look[2][2];    /* the eased stick, -1..1 */
    ShipMotionStep motion_step;
    uint32_t physics_steps; /* completed race physics steps since the last host request */
    unsigned presentation_steps; /* can lead the camera even for a PAL-only recording */
    uint16_t motion_players; /* ships that actually took the first substep */
    uint16_t motion_held;    /* of those, players the countdown held at the update's start */
    uint16_t motion_ai;      /* AI ships that took it */
    uint32_t motion_weapons; /* weapon records whose PAL update flew phase 0 */

    ShipSoundState sound;
    _Alignas(8) uint8_t spu_records[129 * 8];
    uint8_t *samples[65];
    ShipSoundSpatial spatial;
    ShipSoundGeometry sound_geometry;
    ShipSoundEngine sound_engine;
    uint32_t sound_random;
    uint8_t sound_mode;
    ShipMusicSelection music;
    ShipMusicPlaylist playlist;
    unsigned *shuffle_order, shuffle_capacity, shuffle_remaining;
    unsigned music_folder, shuffle_folder, saved_music_folder;
    unsigned music_extended, saved_music_extended;
    unsigned music_track, music_mode;
    /* 8018f034/8018f094: adjusted music TOC and its count. */
    CdlLOC music_toc[101];
    int32_t music_toc_count;
    ShipBiosRandom bios_random;
    uint32_t random_master;    /* 80173a90: persisted master seed */
    int32_t random_pickup;     /* 80173a98: independent pickup stream */
    int32_t random_query;      /* 80173a8c: mixed into 80104a1c/48/74 */
    int32_t clip_width, clip_height; /* 80173a9c/80173aa0 */
    /* Main's stack roster entry (801fff10), published through 801d1b7c. */
    RosterEntry entry;
    /* 801d1b80: MainFeLoop's result, 8012268c's mode (0 after a race pick). */
    int32_t frontend_result;
    /* Persisted challenge result, scores and tallies (8018ad40, 8017c484, 8018ad64). */
    ChallengeResult challenge;
    uint32_t challenge_scores[16];
    uint8_t challenge_tallies[0x24], league[0xac];

    /* Persistent startup resources (80104ac4, 8012482c). */
    QuadTextureResource *texture_table[(0x801a5810 - 0x801a4b90) / 4];
    uint8_t *texture_images[400];
    TexturePositionPair alternate_palettes[60];
    RandomEntry random_entries[32];
    EventScript droid;
    ShipTextureStore textures;
    ShipTextureBatch texture_batch;
    ShipResourceRuntime resources;
    ShipLoadingScreen loading;
    OT_TYPE *resource_tables[2];
    uint8_t view_status[2];
    ShipFontResources fonts;
    ShipHudResources hud;
    POLY_FT4 text_packets[900];
    ShipStartupModels models;
    ShipAnimationAssets animations;
    ShipStartupAssets assets;

    ShipRenderer renderer;
    ShipGameRenderer game_renderer;
    Gte gte;                    /* One geometry context for SDK and game. */
    Gte *previous_gte;
    ShipHudPackets hud_packets;
    ShipRacerRuntime racers;
    ShipLanguageResources language;
    int32_t display_mode;
    int32_t movie_start[5], movie_end[5];
    uint16_t movie_buttons;     /* 801d1b84: movie skip edge history */
    int32_t text_shade;          /* 80173f9c */
    /* Frontend record colour cursor 8017be9c. */
    uint32_t record_color;
    ShipFrontendRuntime frontend;
    ShipGameRace race;
    ShipPortSettings port_settings;
    /* A race demo resumes via the normal pause exit, never by sending menu buttons.
     * `updates` counts the pause updates within this ask, `resumed` is its exit. */
    struct {
        bool blind, watching, director, hide_hud;
        bool save_requested, save_offered;
        uint32_t save_status;
        uint32_t updates;
        LinkRaceResume resume, resumed;
    } race_menu;
    ShipTextInput text;         /* typed keys an editor has not taken yet */
    _Alignas(16) uint8_t temp_heap[SHIP_GAME_TEMP_BYTES];
    _Alignas(16) uint8_t main_heap[SHIP_GAME_MAIN_BYTES];
} ShipGame;

static inline bool ship_game_race_substep_actions(const ShipGame *game)
{
    return game->frame.fixed_race && game->motion_step.count > 1 &&
           game->immediate_race_input && game->race.playback_mode == 1 && !game->frontend_result;
}

const char *ship_settings_title(const ShipGame *, ShipSettingsPage);
ShipSettingsAction ship_port_settings_input(ShipGame *, ShipSettingsPage, const ShipMenuInput *, bool paused);
void ship_port_settings_draw(const ShipGame *, ShipSettingsPage, ShipExtendedTextRenderer *, const ShipMenuText *pause);
void ship_port_settings_hint(const ShipGame *, ShipExtendedTextRenderer *, bool paused, int x, int y, int color);

bool ship_game_save_exists(void);
ShipSaveStatus ship_game_save(ShipGame *game, bool write);
/* With frontend.card_auto: the card save carries only the player names and
 * progress; its settings stay as they were, or as retail defaults in a new
 * save. ship_game_card_defaults takes those defaults before ship3out.cfg's
 * options apply; the first front end loads the save; ship_game_autosave
 * writes it whenever names or progress change. False when a write failed. */
void ship_game_card_defaults(const ShipGame *game);
void ship_game_autoload(ShipGame *game);
bool ship_game_autosave(const ShipGame *game);

/* Opens `assets` (manifest.txt and files/) and applies retail initialized
 * data. The game must stay at this address: frame and controller bind it. */
bool ship_game_open(ShipGame *game, const char *assets);
/* With image, use it instead of extracted assets. Takes ownership and clears
 * *image even on failure. For this case assets may be NULL. */
bool ship_game_open_source(ShipGame *game, const char *assets, ShipDisc *image);
void ship_game_close(ShipGame *game);
/* Main through language selection, before the first boot movie (80115f34).
 * Starts the G clock's audio with CD-DA; music_seed 0 uses the PAL counter. */
void ship_game_boot(ShipGame *game, uint32_t music_seed);
/* Direct STR/XA files, native VLC/MDEC and PAL presentation (80115f34). */
extern const char *const ship_movie_names[5];
int32_t ship_game_movie(ShipGame *game, unsigned index);
/* HITOMI explicitly requests both reward clips in frontend framing. */
void ship_game_movie_cheat(ShipGame *game);
/* 80115d1c: in-race movie framing and restoration of both retained quad banks. */
int32_t ship_game_reward_movie(ShipGame *game, unsigned index);
/* Main after the boot movies up to the first frontend call (801179b8).
 * The SIO link driver (80113c5c, 80115730's 8016192c) has no PC port and is
 * not installed; the CD path table (800f8444) is replaced by ShipFiles. */
void ship_game_startup(ShipGame *game);
/* 80115730's session state; the PC port does not install the SIO driver. */
void ship_game_session_reset(void);
/* Refresh the resource runtime from the live frame owner before using it. */
ShipResourceRuntime *ship_game_resources(ShipGame *game);
/* The frontend call (801179b8) up to MainFeLoop (800dc0b0). NFE code is
 * linked natively; MainFeLoop still consumes NFE.PB's resource entries. */
void ship_game_frontend_open(ShipGame *game);
/* MainFeLoop's startup through its page-bank construction (800d5b54). */
void ship_game_frontend_begin(ShipGame *game);
/* Rebuilds the same page bank after language selection without reloading assets. */
void ship_game_frontend_pages_refresh(ShipGame *game);
/* Continues MainFeLoop through its textures, pad sample, icons, text and
 * editable controls; leaves the resource/scene/sound finish to its caller. */
void ship_game_frontend_assets(ShipGame *game);
/* Completes MainFeLoop initialization; the next step is its first frame. */
void ship_game_frontend_finish(ShipGame *game);
/* Native track selection and decoded playback; no CD-ROM transport. */
void ship_game_music_update(ShipGame *game);
void ship_game_music_reload(ShipGame *game, const char *assets);
unsigned ship_game_music_selected(const ShipGame *game);
void ship_game_music_select(ShipGame *game, unsigned track);
void ship_game_music_label(const ShipGame *, unsigned track, ShipMusicLabel kind, char *text, size_t size);
/* "ARTIST - TITLE", or the title alone for a track without an artist. */
void ship_game_music_song(const ShipGame *, unsigned track, char *text, size_t size, bool uppercase);
bool ship_game_music_choose(ShipGame *, const ShipMenuInput *);
/* 801380cc: four gain steps, pause CD-DA and restore the gain after PAL waits. */
void ship_game_music_fade(ShipGame *game);
/* First frame through input, names and availability, before menu drawing. */
void ship_game_frontend_poll(ShipGame *game);
void ship_game_frontend_prepare_input(ShipGame *game);
/* 800d4d04: the current screen's drawer, item list and legend (800c7908).
 * Screens without a native drawer abort. Input and frame submission remain
 * explicit caller operations. */
void ship_game_frontend_draw(ShipGame *game);
/* MainFeLoop's per-frame navigation, confirm/cancel, start-screen and
 * attract accounting, including the attract movie and the demo-race exit.
 * Screen handlers not yet native abort. */
void ship_game_frontend_input(ShipGame *game);
/* The page selections 800c05b0/800c066c read (mode and track). */
ShipFrontendSelection ship_game_frontend_selection(const ShipFrontendMenuPage *pages);
/* MainFeLoop's fade step, real draw/present queue and card-poll counter. */
void ship_game_frontend_present(ShipGame *game);
/* MainFeLoop's exits: the normal one (loading transition, calibration,
 * texture release and five PAL waits) and the attract demo race's entry
 * setup (random course pick, grid and unlock-gated course advance). */
void ship_game_frontend_end(ShipGame *game);
/* 8012268c through its archived circuit/face-slot resource consumption. */
void ship_game_race_resources(ShipGame *game);
/* The 800fd484 owners as retail's globals bind them (ships, grid, challenge,
 * championship, settings and race limits); phase and link status are copies
 * the caller publishes back when the callee changes them. */
ShipRaceSetup ship_game_race_owners(ShipGame *game);
/* 8012268c's models, markers, lap/grid and initial controls, before trails. */
void ship_game_race_build(ShipGame *game);
/* 80145744: racer reset rings, glow state and mutable trail meshes. */
void ship_game_race_trails(ShipGame *game);
/* 80154484..800efee4: weights/spawns, pad sync, recording and rescue droids. */
void ship_game_trial_save(ShipGame *game);
void ship_game_trial_pose(ShipGame *game, unsigned phase);
void ship_game_race_begin(ShipGame *game);
/* 801406c4: weather/backdrop, debris/trail rings, events, particles, trail order. */
void ship_game_race_scene(ShipGame *game);
/* 800f8464..800edec0: birds, racer clones, texture banks, output list,
 * camera routes, loading end, frame mask/buffers, clip extents and dither. */
void ship_game_race_setup(ShipGame *game);
/* 80124954: release race resources and restore persistent menu ownership. */
void ship_game_race_unload(ShipGame *game);
/* Drain the race's render queue and transition back to loading. */
void ship_game_race_exit(ShipGame *game, bool reset_session);
/* 80116128 after MainFeLoop: 80102770's progress reset; round 0. */
void ship_game_race_session(ShipGame *game);
/* 80116128 after an unloaded race: the next championship round (phase 6),
 * the pause menu's next course (80175ee4: its track, entry phase) or next
 * challenge (80175ee5: phase 8). False returns to the menu. */
bool ship_game_race_next(ShipGame *game);
/* 8012268c's outer-loop prefix: 8012bb58 restart, animation/droid restore,
 * recording begin/restart, marker clear, challenge start and collision mode,
 * up to its first frame (80134c80). The challenge-class branch aborts. */
void ship_game_race_restart(ShipGame *game, int32_t mode);
/* One race frame's input phase: feedback lanes, frame clock, music, output
 * and particle free lists, effect banks, controller history (speed_scale),
 * control decode/recording (801344f8) and the attract-mode idle exit.
 * False when the attract race quit (8012bffc(1), sound 7) ended the race. */
bool ship_game_race_frame_input(ShipGame *game);
void ship_game_race_simulation_init(ShipGame *);
void ship_game_race_frame_ships(ShipGame *);
/* Phase 1..count-1 of the players' and AI ships' motion. False when no ship moved. */
bool ship_game_race_substep(ShipGame *, unsigned phase);
/* steps: the published substeps per PAL update (a replay's may exceed motion_step's). */
void ship_game_watch_draw(ShipGame *, bool begin);
void ship_game_race_motion(ShipGame *, SceneRaceMotion *, SceneRaceMotion *anchor, unsigned phase, unsigned steps);
void ship_game_race_frame_progress(ShipGame *);
void ship_game_race_frame_finish(ShipGame *);
void ship_game_race_frame_post(ShipGame *);
void ship_game_race_frame_effects(ShipGame *);
void ship_game_race_frame_world(ShipGame *);
/* False after the countdown's real race-exit teardown; no view may follow. */
bool ship_game_race_frame_presentation(ShipGame *);
void ship_game_race_view_begin(ShipGame *);
void ship_game_race_view_prepare(ShipGame *, int32_t index);
void ship_game_race_view_hud(ShipGame *, int32_t index);
void ship_game_race_view_ships(ShipGame *, int32_t index);
void ship_game_race_view_shadows(ShipGame *);
void ship_game_race_view_trails_update(ShipGame *, int32_t index, bool first);
void ship_game_race_view_controller(ShipGame *, int32_t index);
void ship_game_race_pause(ShipGame *);
void ship_game_race_results(ShipGame *);
/* 8012c100 from 8012ba1c: the countdown's two text lines (0x109, 0xea). */
void ship_game_race_countdown_text(ShipGame *);
/* The playing track's "ARTIST - TITLE" along the bottom edge after the fly-by
 * starts; RUNNING false under the pause menu. */
void ship_game_race_music_banner(ShipGame *, bool running);
void ship_game_race_view_droid(ShipGame *);
void ship_game_race_view_notifies(ShipGame *);
void ship_game_race_view_effects(ShipGame *);
/* PAL 2X-8X: R's effects at substep `phase`, drawn again from copies through
 * each view's PAL pass into the recorder's substep block. Writes no game
 * state. */
void ship_game_race_step_effects(ShipGame *, const SceneRaceMotion *);
/* PAL 2X-8X: each ship's world trail point at substep `phase`. */
void ship_game_race_step_trails(ShipGame *, unsigned phase);
/* The detached replay's rate for the coming update, including its autopilot coast. */
unsigned ship_game_race_replay_steps(const ShipGame *);
/* PAL 2X-8X: historical exhaust ribbons through the ships' substep points. */
void ship_game_race_step_view_trails(const ShipGame *, const ViewCamera *, unsigned viewed, unsigned phase);
/* Wet-track lights at the substep's ship and camera poses. */
void ship_game_race_scene_reflections(const ShipGame *, ShipEffects *, const ShipRaceStepView *,
                                      const int32_t eye[3], const Section *eye_section, unsigned phase);
void ship_game_race_view_trails_draw(ShipGame *);
void ship_game_race_view_tail(ShipGame *, int32_t index);
void ship_game_race_view_flush(ShipGame *);
void ship_game_race_view_submit(ShipGame *, int32_t index);
bool ship_game_race_frame_end(ShipGame *);
#endif
