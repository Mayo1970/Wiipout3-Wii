/* The window's copy of G's scene stream (wipe/scene.h, docs/r-design.md). */
#ifndef SHIP_DECODED_SCENE_H
#define SHIP_DECODED_SCENE_H

#include "wipe/scene.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { SCENE_VIEWS_MAX = 4, R_SHIP_WALLS = 12, R_KEYED_CONTACTS = 256, R_VRAM_LOG = 32 };

/* The VRAM rows a texture write covered, first to end, at its texture_version. */
typedef struct { uint64_t version; uint16_t first, end; } RVramWrite;

typedef struct {
    SceneClassicFrustum frustum;
    SceneClassicShadow grids[SCENE_SHIP_COUNT];
    unsigned grid_count;
    SceneClassicGlow glows[SCENE_SHIP_COUNT];
    unsigned glow_count;
    size_t instances_first, instances_end;
    size_t runs_first, runs_end;
    size_t patches_first, patches_end;
} ClassicViewData;

typedef struct {
    SceneWallPlane ship_walls[SCENE_SHIP_COUNT][R_SHIP_WALLS]; /* see SCENE_SHIP_WALL */
    uint8_t ship_wall_count[SCENE_SHIP_COUNT];
    SceneWallPlane ship_floors[SCENE_SHIP_COUNT][SCENE_DIRECTOR_FLOORS];
    uint8_t ship_floor_count[SCENE_SHIP_COUNT];
    uint16_t director_ships, supported_wrecks; /* disjoint: only the director eases a lift */
    SceneContact contacts[R_KEYED_CONTACTS]; /* see SCENE_CONTACT, in record order */
    uint16_t contact_count;
    size_t instances_first, instances_end;
    size_t overlays_first, overlays_end;
    float gauge_fill[SCENE_GAUGES];
    uint8_t gauges;
} RemasteredViewData;

typedef struct {
    SceneView view;
    SceneSky sky;
    SceneShadow shadows[SCENE_SHIP_COUNT];
    size_t first, sky_first, end;
    size_t effects_first, effects_end;
    bool has_sky;
    ClassicViewData classic;
    RemasteredViewData remastered;
} DecodedView;

typedef struct {
    SceneContact *planes;
    size_t count, cap;
} RStepContacts;

typedef struct { int32_t lo[3], hi[3]; } SceneBounds;
typedef struct { size_t first; unsigned count; bool packed; SceneBounds bounds; } DecodedModel;
typedef struct { SceneEffect draw; uint32_t camera; } DecodedEffect;
typedef struct { uint32_t key, index; } EffectPose;
typedef struct {
    union { SceneHeader head; SceneOverlay draw; SceneHudDigits digits; };
    uint32_t camera;
} ROverlay;
typedef struct { uint32_t seen, serial; int32_t delta_y[4]; } DecodedTrackMotion;
/* Aliases OT_TYPE, so it shares the primitives' storage order. */
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#pragma scalar_storage_order little-endian
#endif
typedef struct { uintptr_t next, words; } ClassicTag;
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#pragma scalar_storage_order default
#endif
typedef struct { uint32_t first, last, model_at; uint16_t bucket, stage; } ClassicRun;
typedef struct {
    uint8_t *packets;
    size_t packet_bytes, packet_cap;
    ClassicRun *runs;
    size_t run_count, run_cap;
} ClassicPackets;
typedef struct {
    uint32_t offset;
    uint16_t index;
    uint8_t kind, words;
    uint32_t original[9]; /* immutable FT4 (or shorter F3/F4) */
} ClassicPatch;
typedef struct {
    uint32_t glows, glints[SCENE_ROAD_GLINTS];
    SceneRoadGlow glow[SCENE_SHIP_COUNT];
    int32_t glint[SCENE_SHIP_COUNT * SCENE_ROAD_GLINTS][3];
    uint8_t glint_pixels[SCENE_SHIP_COUNT * SCENE_ROAD_GLINTS]; /* half-width in source pixels */
} RRoadSample;

typedef struct {
    SceneTextureTile (*track_coarse)[SCENE_TRACK_COARSE_TILES];
    uint8_t *instances;
    size_t instance_bytes, instance_cap;
    SceneClassicSkyBank *sky_bank;
    uint32_t sky_generation;
    ClassicPackets retained, step[SCENE_VIEWS_MAX];
    ClassicPatch *patches;
    size_t patch_count, patch_cap;
} ClassicSceneData;

typedef struct {
    SceneInstance *instance;
    size_t semis;
    bool screen;
} ResidentScenery;

typedef struct {
    uint32_t hud_clock_ms; /* display offset within the current detached 1X tick */
    size_t sky_vertices, world_semis;
    uint8_t *instances;
    size_t instance_bytes, instance_cap, model_faces;
    size_t model_instances, model_semis;
    bool screen_faces;
    size_t effect_faces, step_effect_faces;
    RStepContacts step_contacts[SCENE_VIEWS_MAX];
    /* CPU-only Full particle floors, [PAL/substep][view]. They must not
     * consume the native keyed contact or shader uniform budgets. */
    RStepContacts private_floors[2][SCENE_VIEWS_MAX];
    RRoadSample road_samples[2][SCENE_VIEWS_MAX];
    unsigned road_sample;
    bool road_previous; /* the adjacent phase (or PAL update) is available */
    bool road_paced;    /* interpolate within the substep when presenting on the clock */
    ROverlay *overlays;
    size_t overlay_count, overlay_cap, overlay_quads;
    /* The last R_VRAM_LOG writes, at texture_version % R_VRAM_LOG. */
    RVramWrite vram_log[R_VRAM_LOG];
} RemasteredSceneData;

typedef struct {
    SceneField field;
    SceneRaceMotion motion;
    uint32_t held, generation, view_count, draw_version;
    bool resident_world, full_world;
    DecodedView views[SCENE_VIEWS_MAX];
    /* Only interpolation endpoints survive from the previous scene. */
    DecodedView previous_views[SCENE_VIEWS_MAX];
    SceneInstance *previous_poses;
    size_t pose_end[SCENE_VIEWS_MAX + 1], pose_cap;
    EffectPose *previous_effects;
    size_t effect_pose_end[SCENE_VIEWS_MAX + 1], effect_pose_cap;
    DecodedEffect *previous_effect_draws;
    size_t previous_effect_cap;
    uint64_t sample_ns, span_ns;
    bool previous; /* the previous_* endpoints hold this scene's predecessor */
    SceneMesh *meshes;
    DecodedTrackMotion *track_motion; /* only strip faces use mutable circuit points */
    uint64_t resource_epoch, track_bank_version;
    SceneTextureTile (*track_banks)[SCENE_TRACK_TILES];
    bool bank_present[SCENE_TRACK_BANKS];
    SceneDraw *draws;
    size_t draw_count, draw_cap;
    DecodedModel *models;
    size_t model_count, model_cap;
    ResidentScenery *scenery;
    size_t scenery_cap, scenery_bytes;
    int16_t (*points)[3];
    size_t point_count, point_cap;
    SceneEffectCamera *effect_cameras;
    size_t effect_camera_count, effect_camera_cap;
    DecodedEffect *effects;
    size_t effect_count, effect_cap;
    /* PAL 2X-8X: the last read's substep effects (SCENE_STEP_VIEW), per
     * view; they replace SCENE_EFFECT_STEPPED effects at step_phase. */
    SceneEffectCamera *step_effect_cameras;
    size_t step_effect_camera_count, step_effect_camera_cap;
    DecodedEffect *step_effects;
    size_t step_effect_count, step_effect_cap;
    size_t step_first[SCENE_VIEWS_MAX], step_end[SCENE_VIEWS_MAX];
    uint32_t step_phase;
    uint16_t *vram;
    uint64_t texture_version, motion_version;
    ClassicSceneData classic;
    RemasteredSceneData remastered;
} DecodedScene;

/* The retail event system routes direct-color screen halves at x=0/256
 * to the displayed VRAM bank. The CLUT is unused and always zero. */
static inline bool r_screen_material(const SceneModelFace *face)
{
    return (face->flags & SCENE_DRAW_TEXTURED) && !face->clut &&
           (face->tpage & 0x1ebu) == 0x120u;
}

typedef struct { float normal[3], distance; } RWallPlane;
/* Contact plane in the half-unit, aspect-scaled track projection. */
RWallPlane scene_wall_plane(const SceneWallPlane *wall, const SceneView *view, const float rotation[9]);

/* Reads one field's section. sample_ns is its scheduled simulation time,
 * or zero when stepping or running unpaced. On failure scene is unusable. */
bool scene_read(DecodedScene *scene, const uint8_t *section, size_t bytes, uint64_t sample_ns,
                  char *error, size_t error_size);
const SceneInstance *scene_previous_pose(const DecodedScene *scene, unsigned view, uint32_t owner);
const DecodedEffect *scene_previous_effect(const DecodedScene *scene, unsigned view, uint32_t key);
/* The ship's pose at the published substep, or NULL to use the PAL scene. */
const SceneRacePose *scene_live_pose(const SceneRaceMotion *motion, unsigned ship);

/* Both renderers turn the PAL footprint with the hull, not the cached
 * gameplay direction vectors. The pose is relative to this PAL update. */
static inline void scene_shadow_axes(float axis[2][3], const SceneShadow *shadow, const SceneRacePose *live)
{
    for (unsigned a = 0; a < 3; ++a) {
        axis[0][a] = axis[1][a] = 0;
        for (unsigned k = 0; k < 3; ++k) {
            const float turn = live->rotation[a * 3 + k] * (1.0f / 4096);
            axis[0][a] += turn * shadow->across[k];
            axis[1][a] += turn * shadow->aft[k];
        }
    }
}
void scene_free(DecodedScene *scene);

#endif
