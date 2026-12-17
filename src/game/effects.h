/* Native effect state. Scalar records retain retail widths; packet links and
 * resource references are host pointers. Scratch words are caller-owned because
 * particle kind 3 deliberately consumes earlier scratch contents. */
#ifndef SHIP_GAME_EFFECTS_H
#define SHIP_GAME_EFFECTS_H
#include <libgte.h>
#include "gte_native.h"
#include "renderer.h"
#include "heap_blk.h"
#include "particle_pool.h"
#include "event_ring.h"
#include "quad_texture.h"
#include "view.h"
#include "debris.h"
#include "backdrop.h"
#include "ship.h"
#include "racer.h"
#include "lane_table.h"
#include "spawn_record.h"
#include "object_header.h"
#include "wipe/scene.h"

typedef struct {
    SpawnRecord records[4];
    POLY_FT4 packets[3][4][3];
} ShipSpawnEffects;

typedef struct {
    VECTOR vertices[2][4];
    uint8_t visible[2], reserved[2];
    int32_t weight[2];
    uint16_t phase[2];
    int32_t blocked[2];
} ShipLockOn;

_Static_assert(sizeof(ShipLockOn) == 152, "scalar lock-on state");

/* Render-only companion to the two retail lock slots. Keep the source used
 * for their accepted quad even when the effect draws a retained slot. */
typedef struct {
    SceneEffectCamera view;
    int16_t anchor[3], xy[4][2];
} ShipLockOnOverlay;

typedef struct {
    int32_t intensity;
    POLY_FT4 quads[3][16];
} ShipShadow;

typedef struct {
    ShipShadow *shadows;
    const Circuit *circuit;
    const Racer *racers, *active;
    const int16_t *order, *phase;
    unsigned count, buffer;
    unsigned phase_step; /* PAL 2X-8X: the phase's advance by the next update */
    int32_t enabled;
    bool classic_grid;
} ShipShadowEffects;

typedef struct {
    const LaneTable *lanes;
    TILE *tiles;
    TILE_1 *dots;
    unsigned buffer;
    uint32_t *random_state;
} ShipWeatherEffects;

typedef struct {
    uint32_t index;
    ParticlePoolRecord *records;
    POLY_FT4 templates[24];
    uint32_t free_count, free_indices[31];
    SceneWallPlane walls[31];
    uint16_t lifetimes[31];
} ShipParticleStorage;

/* Retail's ring: 256 records, mask 255. PAL 2X-8X trails missile smoke every
 * substep (weapon_missile.h), so substepped races widen the mask to the full
 * capacity and the ring keeps as long a span of updates. */
enum { SHIP_EVENT_CAPACITY = SCENE_EVENT_CAPACITY, SHIP_SMOKE_RGB = 0x181820 };
typedef struct {
    uint32_t index;
    EventRec48 records[SHIP_EVENT_CAPACITY];
    uint16_t lifetimes[SHIP_EVENT_CAPACITY]; /* R motion identity across ring reuse */
    uint32_t mask; /* native, after retail's index and records */
} ShipEventStorage;

typedef struct {
    const QuadTextureResource *const *textures;
    const int16_t *phase;
    const int32_t *energy;
    int16_t texture_base;
    uint8_t green, blue;
    uint8_t phase_step; /* PAL 2X-8X: the phase's advance by the next update */
} ShipMarkerEffects;

typedef struct ShipDebrisWall {
    const TrackPoint *point;
    const Normal *normal;
} ShipDebrisWall;

static inline DebrisRecord *ship_debris_next(DebrisRing *ring, const ShipDebrisWall *wall)
{
    ring->index = ((uint32_t)ring->index + 1u) & (uint32_t)ring->mask;
    ++ring->lifetimes[ring->index];
    if (ring->walls) {
        if (wall) ring->walls[ring->index] = *wall;
        else ring->walls[ring->index].point = NULL;
    }
    return &ring->records[ring->index];
}

typedef struct {
    DebrisRing debris;
    DebrisTrailRing trails;
    ShipDebrisWall walls[128];
    ObjectHeader *const *models; /* first slot model per racer, not a retail slot overlay */
    Ship *ships;
    LINE_G2 *lines;
    LINE_G4 *trail_lines;
    unsigned buffer;
    bool trails_enabled;
    uint32_t *random_state;
} ShipDebrisEffects;

typedef struct {
    BackdropState *state;
    TILE *tiles;
    POLY_G4 *quads;
    const struct ShipBackdropLifetimes *lifetimes;
    int32_t tile_offset;
} ShipBackdropEffects;

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#pragma scalar_storage_order little-endian
#endif
typedef struct {
    ShipRenderer *renderer;
    ViewCamera *camera;
    /* ShipRenderer.shared: kind-three particles read the words the
     * renderers and effects left after their screen pair. */
    union {
        uint32_t scratch[256];
        ShipTriangleWorkspace triangle_workspace;
    };
    const QuadTextureResource *particle_texture, *event_texture, *event_texture_two;
    const POLY_FT4 *particle_templates[2];
    ParticlePoolRecord *particles; /* 31 slots */
    const SceneWallPlane *particle_walls;
    const Circuit *circuit;        /* scene only: particles' floor contacts */
    const uint16_t *particle_lifetimes;
    EventRec48 *events;            /* first of the ring's records, not the retail prefix word */
    const uint16_t *event_lifetimes;
    const uint32_t *event_mask;    /* records visited: the ring's mask, 255 retail */
    int32_t dither;
} ShipEffects;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#pragma scalar_storage_order default
#endif

/* Host copy of screen words left in scratch, for readers that take a pointer. */
typedef struct { uint32_t w[8]; } ShipScratchWords;
static inline ShipScratchWords ship_effect_scratch(const ShipEffects *ctx, unsigned first)
{
    ShipScratchWords out;
    for (unsigned k = 0; k < 8; ++k) out.w[k] = ctx->scratch[first + k];
    return out;
}

typedef struct {
    const int16_t *vertices;
    const uint8_t *sections;
    const ViewObject *transform;
    const MATRIX *light;
    unsigned vertex_last, section_count;
    SVECTOR *workspace;
    void (*observe)(const struct SceneModelFace *face, const uint32_t *classic_xy);
} ShipHull;

void ship_effect_spawn_init(ShipSpawnEffects *, const QuadTextureResource *const textures[3]);
/* 8011daa0: fills the first record with life <= 0 (none: no draws). Sets
 * life 1, enabled 1, active 1, position, owner and count (truncated to
 * halfwords), size, kind and the first three words of a and b. Five
 * ship_effect_random draws follow in order: duration r % 10 + 20 (also the
 * initial duration), a discarded draw (count 1 scales 0x80000, otherwise
 * 0x30000), random r % 31, angle r % 4095 and drift r % 48 - 24. decay is
 * -(scale / duration); zero and state clear. Colour bytes, vector pads, the
 * unknown words and packets survive. */
void ship_effect_spawn(ShipSpawnEffects *, uint32_t *random_state, int32_t x, int32_t y, int32_t z,
                       int32_t owner, const VECTOR *a, const VECTOR *b, int32_t kind, int32_t size,
                       int32_t count);
/* 8011c598: position += a, a += b. Enabled 1: scale += decay, size += random,
 * angle += drift, drift += zero, then scale clamps below at 0 and size to
 * 0..4096. Enabled 2: a record with state <= 0 and kind 0 adds decay to
 * scale (clamped at 0); then one draw, and four more when it is 1 mod 5
 * (retail builds an unused particle from them). Enabled 0: size += random,
 * clamped below at 0. Sums wrap. */
void ship_effect_spawn_step(SpawnRecord *, uint32_t *random_state);
/* Retail inputs of 8011cdcc besides the record pool. */
typedef struct {
    const QuadTextureResource *const *frames; /* DAT_801d5370: 16 */
    const QuadTextureResource *const *fades;  /* DAT_801d53f0: 8 */
    const QuadTextureResource *spark;         /* DAT_801d536c */
    const Ship *ships;                        /* DAT_801d7038: 15 */
    uint32_t *random_state;                   /* cosmetic_random (80173a94) */
    int32_t aspect;                           /* DAT_80173af0 */
    unsigned buffer;                          /* display_buffer_index */
    bool stepped;                             /* PAL 2X-8X: the update moved the records */
} ShipSpawnFrame;
/* 8011cdcc: each record with life > 0 steps (8011c598), counts kind down to
 * 0 and draws only at 0. Then state counts down; at <= 0 the initial
 * duration counts down, and at 0 reloads from duration while life drops.
 * Position is record + camera object + (owner >= 0) the owner ship's
 * position, wrapping; |x| or |z| (8014b3d4) above 32767 skips. RTPS projects
 * the truncated halfwords on the bound GTE; a FLAG with any of 0x80460000
 * skips. Each enabled branch then fills its retained packet copy
 * (packets[bank][slot][buffer]), links it at SZ3 >> 6 and moves the record
 * by a:
 * - 0 (bank 0): colour bytes, size scaled by 64 plus ((1024 - z) << 7) >> 10
 *   below depth 1024, frames[life];
 * - 2 (bank 2): grey scale >> 12, size scaled by (64 + distance adjust) times
 *   the fade factor for min(life, 7), fades[min(life, 7)];
 * - 1 (bank 1): grey scale >> 12, size scaled by 128 + distance adjust,
 *   corners rotated by angle + 0, 0x400, 0xc00 and 0x800, spark.
 * Distance adjust is ((1024 - z) << 6) >> 10 below 1024 and -min((z - 4096)
 * >> 3, 48) beyond 4096. Heights are scale >> 12, widths h * aspect / 160,
 * and quads rise by scale >> 13 and centre by w >> 1. tpage uses count as
 * the blend mode. An owner above 14, an enabled-0 life above 15 or a drawing
 * buffer above 2 aborts: retail reads past the ships, frame textures or packet
 * copies. */
void ship_effect_spawns(ShipEffects *, ShipSpawnEffects *, const ShipSpawnFrame *);
/* 80157be0: projects the target's position plus the camera object's
 * translation (wrapping, then truncated to halfwords) with RTPS on the bound
 * GTE. A FLAG with any of bits 0x80460000 sets blocked[slot]. Otherwise
 * blocked[slot] clears, visible[slot] becomes 1 and corner k = 0..3 becomes
 * SXY2 + (rx * rsin(phase + k * 0x400) >> 12, ry * rcos(...) >> 12), where
 * ry = min(0xbb80 / max(SZ3, 1), 80) >> 1, rx = ry * aspect (DAT_80173af0)
 * / 160, both plus 4 * weight[slot], wrapping, and at least 8. Corner z and
 * pad survive. Retail's target comes from DAT_801d7038, the same array 801582ac
 * receives. */
void ship_lock_on_project(ShipLockOn *, int32_t slot, const Ship *target, const ViewCamera *,
                          int32_t aspect, Gte *, ShipLockOnOverlay *overlay);
/* 801582ac: the player ship (ship_index of the racer DAT_801a5840) with
 * pickup 7 and flags 0x40 projects, for targets 0..14 and then slots 0..1,
 * each slot naming that target into its lock-on state (DAT_801e9e74[player]).
 * Retail rechecks pickup and flags per pair; neither changes. A player past
 * 14 (retail reads past the ships and states) aborts. */
void ship_lock_on_targets(ShipLockOn locks[15], const Ship ships[15], uint8_t player,
                          const ViewCamera *, int32_t aspect, Gte *, ShipLockOnOverlay (*overlays)[2]);
void ship_effect_lock_on(ShipRenderer *, const Ship *, ShipLockOn *, const QuadTextureResource *,
                         int32_t mode, bool suppressed, const ShipLockOnOverlay overlays[2]);
void ship_effect_hull(ShipRenderer *, const ShipHull *, const ViewCamera *, const uint8_t color[3]);
POLY_FT4 *ship_effect_texture_rect(ShipRenderer *, const QuadTextureResource *, int32_t x,
                                   int32_t y, int32_t width, int16_t height, int16_t semi,
                                   int16_t blend, int16_t flat);
void ship_effect_screen_sprite(ShipEffects *, int32_t x, int32_t y, int32_t depth, int32_t size,
                               CVECTOR, int32_t fade, const int32_t relative[3]);
void ship_effect_screen_shade(ShipRenderer *, const DRAWENV *, uint32_t *random_state, CVECTOR);
void ship_effect_particle_init(ShipParticleStorage *, heap_blk *,
                               const QuadTextureResource *const textures[24]);
/* Initialization clears only the first 255 active bytes (and the native
 * records past retail's 256). The ring has mask + 1 backing records;
 * insertion advances before writing, including slot mask. Renderer/update
 * consumers retain their original mask-record traversal. */
ShipEventStorage *ship_effect_event_init(heap_blk *);
/* Sets the mask: 255, or SHIP_EVENT_CAPACITY - 1 when wide. A change clears
 * slot 255, which the narrow ring fills but never visits, and narrowing the
 * records past it. */
void ship_effect_event_widen(ShipEventStorage *, bool wide);
void ship_effect_event_spawn(ShipEventStorage *, uint32_t id, const VECTOR *position,
                             const VECTOR *velocity, const VECTOR *acceleration,
                             uint32_t color, uint32_t progress_rate, uint8_t size);
/* Rebuild scans zero-active slots 0..30 in ascending order; spawn pops the
 * last index. Reset clears active bytes only: rebuilding is a separate call.
 * Inputs are live native vectors/Section pointers, never serialized bytes.
 * An exhausted spawn leaves both records and caller-owned RNG unchanged. */
void ship_effect_particle_rebuild(ShipParticleStorage *);
void ship_effect_particle_spawn(ShipParticleStorage *, uint32_t *random_state, uint8_t id,
                                const VECTOR *position, const VECTOR *velocity,
                                const VECTOR *acceleration, uint32_t color,
                                uint32_t progress_rate, uint32_t size, uint32_t size_delta,
                                uint32_t spin, Section *section);
void ship_effect_particle_reset(ShipParticleStorage *);
/* One original simulation update; expiry does not implicitly rebuild slots.
 * Kind 3/4 use sequence countdown, other kinds use signed wrapped progress. */
void ship_effect_particle_update(ShipParticleStorage *);
/* Includes the id-3 RNG draw after expiry; slot 255 is not updated. */
void ship_effect_event_update(ShipEventStorage *, uint32_t *random_state);
/* Retail 80140c50/80140d28 differ only in the initial 7/15 countdown.
 * No RNG draw, even on success; the unused original operand is omitted. */
void ship_effect_particle_sequence(ShipParticleStorage *, uint8_t id,
                                   const VECTOR *position, uint32_t color,
                                   uint32_t size, uint32_t size_delta,
                                   Section *section, bool long_sequence);
/* 80140e70: three colour draws ((r&31)+64, low byte first), a rate draw
 * ((r&127)+128) and a spin draw ((r&31)-16), then an id-1 spawn (velocity
 * {0,-4,0}, zero acceleration, size 16, delta 4), a long id-3 sequence (size
 * 64) and, after a size draw ((r&31)+32), a short id-4 sequence, all at the
 * position and section. Draws happen even when the pool is exhausted.
 * Retail's fourth colour byte is an unwritten stack byte; at the burst call
 * site it holds 0x80, and the semantic record retains it. Every particle
 * consumer discards it (the fade's code byte is overwritten by setcode). */
void ship_effect_particle_burst(ShipParticleStorage *, uint32_t *random_state,
                                const VECTOR *position, Section *section);
void ship_effect_debris_init(ShipDebrisEffects *, heap_blk *);
/* Retail 801106d0, and its copy 80140a48 that inlines SetPolyF4's two
 * header stores; retail captures verify both against this builder. */
POLY_F4 *ship_effect_flat_quad(ShipRenderer *, const int16_t xy[4][2], CVECTOR, int16_t semi);
POLY_F3 *ship_effect_flat_triangle(ShipRenderer *, const int16_t xy[3][2], CVECTOR, int16_t semi);
void ship_effect_flat_line(ShipRenderer *, const int16_t xy[2][2], int32_t depth, CVECTOR,
                           uint8_t semi);
Section *ship_effect_near_section(Section *, VECTOR);
/* Mode exactly 1 expands the local search. NULL denotes no branch in native
 * loaded circuits; next/prev/branch links must belong to live native owners. */
Section *ship_effect_walk_section(Section *, VECTOR, int32_t mode);
int32_t ship_effect_plane_distance(Gte *, VECTOR point, VECTOR origin, Normal normal);
void ship_effect_normalize(Gte *, VECTOR *);
void ship_effect_surface_glow(ShipEffects *, const Circuit *, Section *, VECTOR *, CVECTOR,
                              bool record, uint32_t motion_key);
/* 800f639c, from 8014683c on debris tracks: glows the surface between a ship
 * and the camera's track projection (800f7024) and, with `sparks`, draws three
 * 800f6e04 sparks along it under the caller's GTE state. Primary-ship facts
 * are sampled by the caller; draws come from `random` (80104aa0). */
typedef struct {
    const Circuit *circuit; /* DAT_801985d4 */
    uint32_t *random;       /* cosmetic_random (80173a94) */
    bool sparks;            /* primary ship lap_number */
    bool starting;          /* primary ship handler is 801196cc */
    bool countdown_camera;  /* primary racer camera is 800e98cc */
    unsigned scene_ship;      /* one-based Classic emitter, zero for native packets only */
    const int32_t *step_eye;  /* non-null for a scene-only substep on the scratch GTE */
    const Section *step_section;
} ShipTrackGlow;
void ship_effect_road_glow(ShipEffects *, const ShipTrackGlow *, Section *, VECTOR *, CVECTOR);
void ship_effect_track_glow(ShipEffects *, const ShipTrackGlow *, Section *, const VECTOR *,
                            CVECTOR);
void ship_effect_track_reflection(const ShipEffects *, const Circuit *, const Section *source,
                                  const Section *eye_section, const int32_t eye_offset[3],
                                  const VECTOR *nozzle, unsigned ship, CVECTOR,
                                  uint32_t tick, unsigned substep, unsigned steps);
ShipShadow *ship_effect_shadow_init(heap_blk *, const Ship ships[15], const QuadTextureResource *,
                                    bool alternate);
void ship_effect_shadows(ShipEffects *, const ShipShadowEffects *, Ship *ships);
/* R's projection direction: the floor normal blended between section centers.
 * 4.12 units, not normalized. */
void ship_effect_floor_normal(const Circuit *, const Section *, const VECTOR *, float out[3]);
void ship_effect_weather(ShipEffects *, const ShipWeatherEffects *);
void ship_effect_particles(ShipEffects *);
struct ShipEffectBirths;
void ship_effect_events(ShipEffects *, const struct ShipEffectBirths *births);
/* 8013bdec. Kind-2 gray fades explicitly use CODE zero in G, including
 * unknown_27 and GTE RGB/FIFO pass-through. Retail loads an unwritten fourth
 * stack byte; reproducing its saved-register/address residue is not a native
 * contract. Motion, lifetime, RGB, trail traversal and RNG remain unchanged.
 * Reached trail models supply the real vertex table and transform; rotation
 * updates that transform's matrix in place. An unbacked model aborts. */
void ship_effect_debris_update(ShipEffects *, ShipDebrisEffects *);
void ship_effect_debris(ShipEffects *, const ShipDebrisEffects *);
void ship_effect_trails(ShipEffects *, const ShipDebrisEffects *);
/* Submit the Full-only pool to the current view without retail projection,
 * packet allocation or consuming one-shot flags. Scratch is private. */
void ship_full_sprites(ShipEffects *);
void ship_full_lines(ShipEffects *, const ShipDebrisEffects *);
void ship_effect_backdrop(ShipEffects *, const ShipBackdropEffects *);
void ship_effect_backdrop_quads(ShipEffects *, const ShipBackdropEffects *);
void ship_effect_drawmode(ShipRenderer *, int32_t dither, uint8_t blend, int32_t depth);
void ship_effect_rotation(MATRIX *, ViewObject *, int16_t, int16_t, int16_t);
int32_t ship_effect_random(uint32_t *);
/* 8014a974 / 8014a8dc: four sequential vx/vy (xy4) or vx/vy/vz (xyz4)
 * copies, d0 from s0 first; pads are untouched. */
void ship_effect_copy_xy4(SVECTOR *, SVECTOR *, SVECTOR *, SVECTOR *,
                          const SVECTOR *, const SVECTOR *, const SVECTOR *, const SVECTOR *);
void ship_effect_copy_xyz4(SVECTOR *, SVECTOR *, SVECTOR *, SVECTOR *,
                           const SVECTOR *, const SVECTOR *, const SVECTOR *, const SVECTOR *);
void ship_effect_trail_points(const ViewCamera *, const RacerResetEntry *, int32_t width,
                              int32_t length, SVECTOR out[4]);
/* 80148780: counts one quad (32-bit wrap, the per-frame 801e5684 total that
 * 801461c4 clears), then writes the trail points with one scale for both
 * axes: origin -axis_a, -axis_b, +axis_a, +axis_b, where origin is the
 * halfword sum of the view object and the record center. Products wrap and
 * shift right 12 with sra; corners keep halfwords, pads are untouched. */
void ship_effect_square_points(const ViewCamera *, const RacerResetEntry *, int32_t scale,
                               int32_t *count, SVECTOR *out0, SVECTOR *out1, SVECTOR *out2,
                               SVECTOR *out3);
/* 80148974: corners around the record center plus the view object, pulled
 * back by dir * length >> 12. Corners are -side, -lift, +side, +lift, where
 * side = up_axis * width >> 12 and lift = (lateral_x, lateral_y,
 * lateral_z) * ((width * 200) >> 8) >> 12. Products wrap and shift with sra;
 * corners keep halfwords, pads are untouched. */
void ship_effect_oriented_points(const ViewCamera *, const RacerResetEntry *, const Ship *,
                                 int32_t width, int32_t length, SVECTOR *out0, SVECTOR *out1,
                                 SVECTOR *out2, SVECTOR *out3);
/* The leading ring tests the last point's flags. Later rings end on
 * RTPT, so their third point sets the OT depth of all four quads. */
static inline uint32_t ship_effect_project_tip(Gte *g, const SVECTOR points[4], uint32_t xy[4], bool first)
{
    if (!first) {
        ship_gte_vector(g, 0, points[3].vx, points[3].vy, points[3].vz);
        gte_execute(g, SHIP_GTE_RTPS);
        xy[3] = gte_read_data(g, 14);
    }
    for (unsigned i = 0; i < 3; ++i)
        ship_gte_vector(g, i, points[i].vx, points[i].vy, points[i].vz);
    gte_execute(g, SHIP_GTE_RTPT);
    for (unsigned i = 0; i < 3; ++i)
        xy[i] = gte_read_data(g, 12 + i);
    if (first) {
        ship_gte_vector(g, 0, points[3].vx, points[3].vy, points[3].vz);
        gte_execute(g, SHIP_GTE_RTPS);
        xy[3] = gte_read_data(g, 14);
    }
    return gte_read_ctrl(g, 31);
}
void ship_effect_ship_trail(ShipEffects *, const Ship *, const RacerResetBlock *, int32_t count,
                            int32_t fade, uint32_t *retail_packet_bytes);
POLY_G4 *ship_effect_gouraud_quad(ShipRenderer *, const int16_t xy[4][2], const CVECTOR colors[4],
                                  bool semi, uint32_t *retail_packet_bytes);
void ship_effect_marker(ShipEffects *, const ShipMarkerEffects *, const Ship *, unsigned index,
                        int32_t mode);
void ship_effect_texture_quad(ShipRenderer *, const int16_t xy[4][2], int32_t depth, CVECTOR color,
                              bool semi, const QuadTextureResource *);
void ship_effect_normal(Gte *, VECTOR *out, const VECTOR *first, const VECTOR *origin,
                        const VECTOR *second);
/* 8014d4b4 (called only by the gate hazard launcher 8014d964): writes the
 * face's basis to the row-major matrix. Column 0 is point[2] - point[1];
 * column 1 is ship_effect_normal(point[3], point[2], point[1]) = e; column 2
 * is ship_effect_normal(point[2] + e, point[2], point[1]). Each column is
 * divided by SquareRoot0 of its wrapped squared length after a << 12
 * (truncating, stored as halfwords); column 0 squares through GTE SQR. A
 * zero length aborts (retail break 7).
 * The face's point indices must lie in `points`. */
void ship_effect_face_basis(Gte *, int16_t matrix[9], const TrackPoint *, const TrackFace *);
enum { SHIP_FLARE_CLASSIC = 1, SHIP_FLARE_SCENE = 2, SHIP_FLARE_BOTH = 3,
       SHIP_FLARE_SOCKET = 4 }; /* use the hull's lens for the scene output */
void ship_effect_flare(ShipEffects *, const VECTOR *, int32_t size, CVECTOR color, uint8_t alpha,
                       unsigned output);
void ship_effect_screen_fan(ShipEffects *, const VECTOR *, int32_t size, int32_t count,
                            CVECTOR edge, CVECTOR center, uint8_t alpha, unsigned output);
void ship_effect_halo(ShipEffects *, unsigned ship, const VECTOR *, CVECTOR color,
                      int32_t volume, int32_t page, unsigned output);
int32_t ship_effect_glow_volume(int32_t *brightness, const uint32_t *pixels, int32_t total, uint32_t mask);
void ship_effect_axis_fan(ShipEffects *, const VECTOR *, const VECTOR *a, const VECTOR *b,
                          int32_t radius, int32_t count, CVECTOR edge, CVECTOR center,
                          uint8_t alpha);
/* 80149930: glow box for the record block->entries[block->value] (the
 * caller's player-racer reset block for this ship) and its ship. Builds the
 * oriented points (width 42, length 0), draws a white radius-2 and a
 * black-edged, class-coloured radius-6 axis fan (12 segments, alpha 255) at
 * the record center with axes (lateral_x/y/z) * 18 >> 12 and
 * up_axis * 18 >> 12, then projects the four points (RTPT, then RTPS for
 * the fourth) on the current GTE. The signed screen extremes start at
 * (512, 256) and (-1, -1); the box stores halfword left/top/width/height.
 * A box with 0 < left < 511 - width, 0 < top < 255 - height and a nonzero
 * area stamps glow_box_clock with clock; any other box adds 256 to top while
 * page is 0. Ship classes above 7 abort when the class colour is read,
 * after the first fan. block->value must index entries, as the ring writer
 * keeps it. */
void ship_effect_glow_box(ShipEffects *, const RacerResetBlock *block, const Ship *ship,
                          RacerTrailState *state, int32_t clock, int16_t page);
/* 80145544: glow visibility 0..255 from the previous readback. Returns 0
 * unless state->glow_box_clock is clock or clock - 1 and the signed box area
 * width * height is nonzero and at most 0x1000. A type-zero racer
 * (8013491c on racers/index) then counts, over the first area >> 1 words of
 * pixels, the halfwords with every mask bit set (0x4210 while the player
 * racer is destroyed, else 0x7fff), smooths lit * 255 / area into
 * glow_brightness (halfway from it, floored at 0), returns that times 8 clamped
 * to 0..255 and queues StoreImage of the box into pixels (0x1000 words).
 * As in retail, which passes the state box as the RECT, a read the idle GPU
 * runs at once stores LIBGPU's clamped width (0..1024) and height back into
 * the state; a queued read clamps only its copy. Boxes outside VRAM are
 * reachable (a failing box sampled under the previous clock's stamp) and
 * are transferred as LIBGPU does. Other racers return 0. */
int32_t ship_effect_glow_sample(RacerTrailState *, const Racer *racers, int32_t index,
                                const Racer *player, int32_t clock, uint32_t pixels[0x1000]);
#endif