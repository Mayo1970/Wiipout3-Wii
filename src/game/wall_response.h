/* Game-code notice: src/game/UPSTREAM_NOTICE. */
#ifndef SHIP_GAME_WALL_RESPONSE_H
#define SHIP_GAME_WALL_RESPONSE_H
#include <libgte.h>
#include "debris.h"
#include "racer_damage.h"
#include "ship.h"
#include "track.h"
#include "view.h"
#include "wipe/gte.h"
#include <stdbool.h>
#include <stdint.h>

/* Inputs of the wall responses 800eac7c and 800eb158. Damage 0x81
 * (801562b8) goes through damage, whose racers hold the feedback lanes
 * (80134ce8) and whose sound state plays sample 5. first is the viewed
 * racer's camera (801910e0[8019be44].camera); second is 8018ae98's when
 * DAT_8018ae94 is nonzero, else NULL. */
typedef struct {
    const ShipDamage *damage;
    const ViewCamera *first, *second;
    int32_t mode;                   /* collision_response_mode, 80173300 */
    DebrisRing *debris;             /* DAT_801e1b10, for 80140f9c */
    uint32_t *random;               /* 80173a94, for 80140f9c */
    bool substepped;                /* contact correction replaces retail's extra full drift */
} ShipWallResponse;
/* 800eac7c: a wall hit at position (its pad unread). In mode 2, force =
 * -distance clamped to 50..150; velocity gains normal * 2 * force / 80 in
 * x and z and (normal.y >> 1) * force / 80 in y (truncating), position
 * gains velocity >> 6, then velocity loses (velocity * 5) >> 4 per axis;
 * rate[0] gains (speed >> 6) + 100 for a positive spin, else loses it.
 * Then sample 5 (gain 0x1180) plays at position for first and second, a
 * ship without flags_ec bit 1 gets feedback effect 0x6400 (priority 1,
 * payload 0xe6), and damage 0x81 applies with amount 0. Words and halfwords
 * wrap. A ship_index above 14 aborts: retail's damage reads past the
 * racers. */
void ship_wall_hit(Ship *ship, const TrackFace *face, int32_t spin, int32_t distance, VECTOR position,
                   const ShipWallResponse *);
/* COLLIDE's own mode, because retail's mode 0 has no response: WipEout 1's mirrored velocity at half
 * speed, with a constant push off the wall. */
enum { SHIP_WALL_REBOUND = 4 };
void ship_wall_rebound(Ship *ship, const TrackFace *face, int32_t spin, int32_t turn, bool substepped);
/* 800eb158: a wall scrape. strength = -distance, clamped to 50..150 only in
 * mode 2, where velocity gains normal * 2 * strength / 80 in x and z and
 * (normal.y >> 1) * strength / 320 in y, position gains velocity >> 6, and
 * velocity loses (velocity * 5) >> 4 in x and z and >> 5 in y; rate[0]
 * gains min((speed >> 3) + 200, 900) for a positive spin, else loses it.
 * At = position + (dir >> 3): sample 5 (gain 0x1180) plays there for first
 * and second. Damage 0x81 applies with amount min(4 * scale, (scale *
 * strength) >> 5), scale being the damage table's entry for 0x81
 * (80178394); then a ship without flags_ec bit 1 gets feedback effect
 * 0xbe00 (priority 1, payload 0xe6), and eight debris records (80140f9c)
 * spawn at At with velocity >> 6. Words and halfwords wrap. A ship_index
 * above 14 aborts, as for the hit. */
void ship_wall_scrape(Ship *ship, const TrackFace *face, const TrackPoint *corner,
                      int32_t spin, int32_t distance, const ShipWallResponse *);
enum { SHIP_WALL_SCRAPE_LIMIT = 150 };

/* Time of the last response, not the last probe that touched the wall. */
typedef struct {
    const TrackFace *face;
    int64_t time;
    int32_t speed;                  /* incoming alignment target */
    VECTOR separation;              /* travel removed from the hull, not from the PAL probes */
    int16_t blocked;                /* nose travel stopped by intervening probes */
    bool nose;
    bool touching;                  /* nose still on this face in this step */
    /* At most two branch faces per probe pass, eight passes per tick.
     * Ages are relative to time, so replay needn't store 15 more clocks. */
    uint8_t count;
    struct { uint16_t face, age; } prior[15];
} ShipWallImpact;

/* Inputs of the wall contact pass 800ecb6c. The responses' damage context
 * also supplies the racers (801910e0, for 800eaf60) and the race flags
 * (8018ae34, whose height_gate enables the height test). */
typedef struct {
    ShipWallResponse response;      /* 800eb158 and 800eac7c */
    const Circuit *circuit;         /* DAT_801985d4 */
    uint8_t track;                  /* DAT_801d1b7c[5], for 801025e4 */
    int32_t selected;               /* DAT_8019be44, for 800eaf60 */
    int16_t *levels;                /* DAT_8017622c[2], for 800eaf60 */
    Gte *gte;                       /* 800ed8ac's SQR and 800eaa04 */
    ShipWallImpact *impacts;        /* per ship, for subdivided PAL motion */
    int64_t now;                    /* ship_motion_time at this probe */
} ShipWallContact;
/* 800ecb6c: the wall contact pass over a section's faces. probe[0] is the
 * ship's position, probe[1] its nose and probe[2..3] its sides (800ed48c).
 * The first flag-1 face from section->face gives point[0], point[1] and
 * point[3]. With height_gate set, a point[0] y at least 0x5dd above
 * probe[0] returns -1. along = (p0 - p1) . dir; towards = (section - probe[0])
 * . (p0 - p3); words wrap. On an alternate track (801025e4) with at least 5
 * faces the scan starts at face 0 for face_count faces and a positive
 * towards negates along; otherwise a positive towards negates along and
 * scans the skipped faces from 0, and the rest scan face_count - (skipped
 * + 2) faces from skipped + 2. An empty scan returns -1 unless the section
 * has at least 7 faces, which always scan all faces from 0 (the emptiness
 * test still decides -1). Counts are signed halfwords.
 *
 * Each scanned face skips over flag-1 faces (counting them) and takes the
 * plane distance (800ed8ac) of its point[0] to each probe. probe[1] at or
 * below zero scrapes (800eb158, spin along) in mode 1, or in other modes
 * when 800eaa04 (mode 1, so face+1 is unread) contains it. Each side probe
 * at or below zero that 800eaa04 contains is soft (800eaf60) when section
 * flags & 0xc, else a hit (800eac7c) after a scrape and soft otherwise. Returns 1 after the first face with any
 * response, else 0. Retail passes uninitialised probe pads to the callees,
 * which read none; native passes probe's own. The flag-1 walks are unbounded
 * as in retail: shipped sections always reach one. All reached point
 * indices must have backing. */
int32_t ship_wall_contact(Ship *ship, const VECTOR probe[4], const Section *section, int32_t mode,
                          const ShipWallContact *);
/* 800ed48c: the ship's wall collision. Ship flags bit 3 is set when
 * (p[0] - p[1]) . dir >= 0 for the circuit points named by point, else
 * cleared. The probes are the position, position + (dir >> 3) and
 * position -/+ (side >> 4) - (dir >> 4), side being the ship's words at
 * +0x38/+0x3c/+0x40; words wrap. The section's flags and links then pick
 * up to three neighbours, each tested by 800ecb6c in mode 0:
 * - flags & 8 (else flags & 4): left = prev (next), other = next (prev);
 *   right = left. When left branches, right walks prev and left walks
 *   next, each at least one step, to the first section without a branch;
 * - otherwise a branching next gives other = prev, right = next and left =
 *   its branch, else a branching prev gives other = next, right = prev and
 *   left = its branch.
 * The section itself is tested in mode 0 when a neighbour was picked, else
 * mode 1. The order is other, right, left, the section; the first result
 * of 1 ends the collision. When the section returns -1 and branches, its
 * branch is tested, and unless that returns 1, next and prev are each
 * tested when they do not branch. NULL means no branch (retail: -1). The
 * walks are unbounded as in retail; shipped tracks always reach a section
 * without a branch. Retail's probe pads are uninitialised and unread. */
void ship_wall_collision(Ship *ship, const int16_t point[2], const ShipWallContact *);
#endif
