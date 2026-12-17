/* Derived from ag3-decomp; game-code notice: src/game/UPSTREAM_NOTICE. */
#include "effects_internal.h"
#include <math.h>
#include "shadow_grid.h"

static const TrackFace *floor_face(const Circuit *circuit, const Section *section)
{
    const TrackFace *face = &circuit->faces[section->face];
    while (!(face->flags & 1))
        ++face;
    return face;
}

/* How far p is from a's center towards b's; unclamped. */
static double section_progress(const Section *a, const Section *b, const double p[3])
{
    double along = 0, length = 0;
    for (unsigned i = 0; i < 3; i++) {
        const double d = (double)b->pos[i] - a->pos[i];
        along += (p[i] - a->pos[i]) * d;
        length += d * d;
    }
    return length ? along / length : 0;
}

void ship_effect_floor_normal(const Circuit *circuit, const Section *from, const VECTOR *position, float out[3])
{
    const double p[3] = {position->vx, position->vy, position->vz};
    const Section *to = from->next;
    double t = section_progress(from, to, p);
    if (t < 0) {
        to = from;
        from = from->prev;
        t = section_progress(from, to, p);
    }
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    const Normal *a = &floor_face(circuit, from)->normal, *b = &floor_face(circuit, to)->normal;
    out[0] = (float)(a->vx + (b->vx - a->vx) * t);
    out[1] = (float)(a->vy + (b->vy - a->vy) * t);
    out[2] = (float)(a->vz + (b->vz - a->vz) * t);
}

static void scene_shadow(const Circuit *circuit, const Ship *ship, const POLY_FT4 quads[16],
                         unsigned id, int intensity, int later)
{
    const Section *section = ship->section;
    const Section *receivers[SCENE_SHADOW_SECTIONS] = { section, section->prev, section->next, section->branch };
    float normal[3];
    ship_effect_floor_normal(circuit, section, &ship->pos, normal);
    SceneShadow shadow = {
        .ship = id, .normal = {(int16_t)lroundf(normal[0]), (int16_t)lroundf(normal[1]), (int16_t)lroundf(normal[2])},
        .center = {ship->pos.vx, ship->pos.vy, ship->pos.vz},
        .uv = { ship_asset_u16(PSYZ_PRIM_AT(&quads[0], u0)), ship_asset_u16(PSYZ_PRIM_AT(&quads[15], u3)) },
        .tpage = quads[0].tpage, .clut = quads[0].clut,
        .rgb = { quads[0].r0, quads[0].g0, quads[0].b0 },
    };
    if (intensity >= 0) shadow.rgb[0] = shadow.rgb[1] = shadow.rgb[2] = intensity;
    memcpy(shadow.next_rgb, shadow.rgb, sizeof shadow.rgb);
    if (later >= 0) shadow.next_rgb[0] = shadow.next_rgb[1] = shadow.next_rgb[2] = later;
    const int32_t side[3] = {ship->lateral_x, ship->lateral_y, ship->lateral_z};
    for (unsigned a = 0; a < 3; a++) {
        shadow.across[a] = ((int64_t)side[a] * 25) >> 8;
        shadow.aft[a] = -(((int64_t)ship->dir[a] * 25) >> 8);
    }
    for (unsigned i = 0; i < SCENE_SHADOW_SECTIONS; i++) {
        if (!receivers[i]) continue;
        shadow.first[i] = receivers[i]->face;
        shadow.count[i] = receivers[i]->face_count;
    }
    ship_scene_shadow(&shadow);
}

static void check_shadow(const Gte *gte, const ViewObject *camera, const int32_t corners[4][3],
                         const int16_t screen[4][2])
{
    const SceneEffectCamera view = ship_scene_effect_camera(gte);
    const int32_t eye[3] = {camera->x, camera->y, camera->z};
    SceneEffect draw = { .kind = SCENE_EFFECT_POLY, .corners = 4 };
    uint32_t xy[4];
    for (unsigned k = 0; k < 4; k++) {
        for (unsigned a = 0; a < 3; a++) draw.xyz[k][a] = (uint32_t)corners[k][a] + (uint32_t)eye[a];
        xy[k] = (uint16_t)screen[k][0] | (uint32_t)(uint16_t)screen[k][1] << 16;
    }
    ship_scene_effect_verify(&view, &draw, xy, "shadow");
}

void ship_effect_shadows(ShipEffects *ctx, const ShipShadowEffects *state, Ship *ships)
{
    Gte *g = ctx->renderer->gte;
    unsigned mask = state->racers[state->active->ship_index].local_view_slot == 1 ? 2 : 32;
    for (unsigned index = 0; index < state->count; ++index) {
        unsigned id = state->order[index];
        Ship *ship = &ships[id];
        uint32_t flags = ship->flags_ec;
        if (((flags & 0x10000) && id != state->active->ship_index) ||
            (id == state->active->ship_index && (ship->flags & 0x10004)) ||
            (flags & (0x2000 | 0x8000)) || (ship->flags & 0x10))
            continue;
        const bool classic = ship->view_mask & mask;
        const bool record = ship_scene_on && ((state->classic_grid && classic) ||
            ship_scene_in_range(ship->pos.vx, ship->pos.vy, ship->pos.vz));
        if (!classic && !record) continue;
        ShipShadow *shadow = &state->shadows[id];
        const int intensity = id != state->active->ship_index ? -1 :
            flags & 0x10000 ? ((rsin((int32_t)state->phase[id] * 256) >> 7) + 32) & 255 : 128;
        /* PAL 2X-8X: the cloaked player's shadow pulse ramps to the next
         * update's phase (to be validated). */
        const int later = intensity < 0 || !(flags & 0x10000) ? intensity :
            ((rsin((int32_t)(int16_t)(state->phase[id] + state->phase_step) * 256) >> 7) + 32) & 255;
        if (classic && intensity >= 0) {
            shadow->intensity = intensity;
            for (unsigned bank = 0; bank < 3; ++bank)
                for (unsigned i = 0; i < 16; ++i) {
                    POLY_FT4 *packet = &shadow->quads[bank][i];
                    packet->r0 = packet->g0 = packet->b0 = intensity;
                    packet->code = 0x2e;
                }
        }
        POLY_FT4 *quads = shadow->quads[state->buffer];
        if (record) scene_shadow(state->circuit, ship, quads, id, intensity, later);
        /* Full adds only the replayable floor grid for missing casters.
         * Do not touch the game's GTE, packet arena or ordering table. */
        if (!classic && !ship_scene_classic_full) continue;
        const TrackFace *face = floor_face(state->circuit, ship->section);
        int32_t corners[4][3];
        const int32_t side[3] = {ship->lateral_x, ship->lateral_y, ship->lateral_z};
        const int32_t position[3] = {ship->pos.vx, ship->pos.vy, ship->pos.vz};
        for (unsigned a = 0; a < 3; ++a) {
            int32_t forward = (int32_t)((uint32_t)ship->dir[a] * 25) >> 8,
                    across = (int32_t)((uint32_t)side[a] * 25) >> 8;
            corners[0][a] = position[a] + forward - across;
            corners[1][a] = position[a] + forward + across;
            corners[2][a] = position[a] - forward - across;
            corners[3][a] = position[a] - forward + across;
        }
        const int32_t normal[3] = {face->normal.vx, face->normal.vy, face->normal.vz};
        Gte scratch;
        Gte *projection = classic ? g : &scratch;
        if (!classic) scratch = *g;
        for (unsigned a = 0; a < 3; ++a)
            gte_write_data(projection, 9 + a, (uint16_t)normal[a]);
        gte_execute(projection, 0x4aa80428);
        int32_t magnitude = gte_read_data(projection, 25) + gte_read_data(projection, 26) + gte_read_data(projection, 27);
        if (!magnitude)
            magnitude = 1;
        const TrackPoint *origin = &state->circuit->points[face->point[0]];
        const int32_t plane[3] = {origin->vx, origin->vy, origin->vz};
        if (state->classic_grid || !classic) {
            SceneClassicShadow grid = {
                .head = {SCENE_CLASSIC_SHADOW, 0, sizeof grid}, .ship = id,
                .tpage = quads[0].tpage, .clut = quads[0].clut,
                .intensity = intensity >= 0 ? intensity : quads[0].r0, .mode = state->enabled | 0xe1000420u,
            };
            memcpy(grid.plane, plane, sizeof plane);
            memcpy(grid.normal, normal, sizeof normal);
            grid.magnitude = magnitude;
            for (unsigned k = 0; k < 4; ++k) {
                grid.u[k] = quads[k].u0;
                grid.v[k] = quads[4*k].v0;
            }
            grid.u[4] = quads[15].u3;
            grid.v[4] = quads[15].v3;
            ship_scene_classic_shadow(&grid);
        }
        if (!classic) continue;
        shadow_ground(corners, plane, normal, magnitude);
        int16_t screen[4][2];
        int32_t depth[3];
        const ViewObject *camera = ctx->camera->object;
        if (!shadow_project(g, corners, camera, screen, depth)) continue;
        if (ship_scene_check_projection()) check_shadow(g, camera, corners, screen);
        shadow_grid(ctx, screen);
        for (unsigned row = 0; row < 4; ++row) {
            DR_MODE *mode = (void *)ctx->renderer->packets;
            ctx->renderer->packets += sizeof *mode;
            setlen(mode, 2);
            mode->code[0] = state->enabled | 0xe1000420u;
            mode->code[1] = 0;
            shadow_row(ctx, quads, row);
            int32_t selected = depth[row == 3 ? 2 : row];
            ship_effect_drawmode(ctx->renderer, ctx->dither, 1, selected);
            ShipOrderingTag *head = &ctx->renderer->ot[selected >> 6];
            addPrim(head, mode);
            for (unsigned col = 0; col < 4; ++col)
                addPrim(head, &quads[row * 4 + col]);
        }
    }
}
