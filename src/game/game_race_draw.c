/* Native 801303d0 and its ship representation producers.
 * Game-code notice: src/game/UPSTREAM_NOTICE. */
#include "game_main.h"
#include "game_state.h"
#include "game_scalars.h"
#include "ship_appearance.h"
#include "racer_effects.h"
#include "camera_simulation.h"
#include "effects_internal.h"
#include "transform_ops.h"
#include "ship_control.h"
#include "asset.h"
#include "scene_record.h"
#include "game_renderer_internal.h"
#include <stdio.h>
#include "ship_abort.h"
#include <string.h>

/* 800e8514: composed +8, articulation +28, source +48 in the retail
 * slot. These are distinct native MATRIX owners, not a guest slot overlay. */
static void race_model_update(Gte *gte, ShipRaceSlot *slot)
{
    if (!slot->parent) {
        ship_matrix_copy((const MATRIX *)slot->model->transform, &slot->composed);
    } else {
        MATRIX product;
        ship_gte_matrix(gte, 8, &slot->parent->composed);
        for (unsigned column = 0; column < 3; ++column) {
            ship_gte_load_column(gte, &slot->world, column);
            gte_execute(gte, SHIP_GTE_LLIR);
            ship_gte_store_column(gte, &product, column);
        }
        ship_gte_matrix(gte, 8, &product);
        for (unsigned column = 0; column < 3; ++column) {
            ship_gte_load_column(gte, &slot->local, column);
            gte_execute(gte, SHIP_GTE_LLIR);
            ship_gte_store_column(gte, &slot->composed, column);
        }
        const MATRIX *parent = (const MATRIX *)slot->parent->model->transform;
        for (unsigned row = 0; row < 3; ++row) {
            int32_t offset = 0;
            for (unsigned column = 0; column < 3; ++column)
                offset += parent->m[row][column] * slot->world.t[column];
            slot->composed.t[row] = parent->t[row] + (offset >> 12);
        }
        ship_matrix_copy(&slot->composed, (MATRIX *)slot->model->transform);
        slot->model->transform->transform_dirty = 1;
    }
    /* Native names reflect the tree: retail visits +70, then +6c. */
    if (slot->child) race_model_update(gte, slot->child);
    if (slot->sibling) race_model_update(gte, slot->sibling);
}

static void race_ship_point(ShipGame *game, const ObjectHeader *node, const Ship *ship,
                            int16_t x, int16_t y, int16_t z, int32_t out[3])
{
    ViewObject *view = (ViewObject *)node->transform;
    ship_gte_matrix(&game->gte, 8, (const MATRIX *)view);
    ship_gte_vector(&game->gte, 0, x, y, z);
    gte_execute(&game->gte, SHIP_GTE_LLV0);
    int16_t corner[3];
    for (unsigned i = 0; i < 3; ++i) corner[i] = (int16_t)gte_read_data(&game->gte, 9 + i);
    ship_effect_rotation((MATRIX *)view, view, ship->angle[0], ship->angle[1], ship->angle[2]);
    out[0] = view->x + corner[0]; out[1] = view->y + corner[1]; out[2] = view->z + corner[2];
}

static TrackFace *race_ship_face(ShipGameRace *race, const Ship *ship)
{
    TrackFace *face = &race->circuit.circuit.faces[ship->section->face];
    while (!(face->flags & 1)) ++face;
    if (!(ship->flags & 0x20)) ++face;
    return face;
}

static unsigned director_floors(ShipGameRace *race, const Ship *ship, const TrackFace *faces[SCENE_DIRECTOR_FLOORS])
{
    if (ship->flags & 0x10) return 0; /* airborne */
    const Circuit *circuit = &race->circuit.circuit;
    const TrackFace *floor = race_ship_face(race, ship);
    const TrackPoint *origin = &circuit->points[floor->point[0]];
    faces[0] = floor;
    unsigned count = 1;

    /* Only a slope rising from a shared edge can catch a nose or tail.
     * Extending a downhill plane backwards would lift ships over crests;
     * extending a disconnected landing would lift them before a jump. */
    const Section *ends[] = {ship->section->prev, ship->section->next};
    for (unsigned i = 0; i < 2; ++i) {
        const Section *s = ends[i];
        if (!s) continue;
        const TrackFace *face = &circuit->faces[s->face];
        for (int k = 0; k < s->face_count; ++k, ++face) {
            if (!(face->flags & 1) || ((face->flags ^ floor->flags) & 4)) continue;
            unsigned shared = 0;
            int64_t height = 0;
            for (unsigned j = 0; j < 4; ++j) {
                for (unsigned l = 0; l < 4; ++l) shared += face->point[j] == floor->point[l];
                const TrackPoint *p = &circuit->points[face->point[j]];
                height += ((int64_t)p->vx - origin->vx) * floor->normal.vx +
                          ((int64_t)p->vy - origin->vy) * floor->normal.vy +
                          ((int64_t)p->vz - origin->vz) * floor->normal.vz;
            }
            if (shared == 2 && height > 0) faces[count++] = face;
            break;
        }
    }
    return count;
}

static unsigned race_ship_visual_index(const ShipGameRace *race, const Ship *ship, unsigned index)
{
    unsigned selected = index;
    if ((race_phase == 1 && index == (unsigned)race_replay_target_index) || (ship->flags_ec & 0x10000))
        selected = (unsigned)race->models.preview[(ship->flags_ec & 0x10000) &&
                                                index == (unsigned)race_secondary_racer_index];
    if (selected >= 14) {
        fprintf(stderr, "[G] unbacked full ship model %u/%u: 8012f500\n", index, selected);
        abort();
    }
    return selected;
}

static void race_ship_full(ShipGame *game, unsigned index, bool record)
{
    ShipGameRace *race = &game->race;
    Ship *ship = &race_ships[index];
    const unsigned selected = race_ship_visual_index(race, ship, index);
    const uint32_t owner = record ? SCENE_OWNER_SHIP + index * 4 : 0;
    ObjectHeader *node = race->models.slots[selected * 3].model;
    ViewObject *view = (ViewObject *)node->transform;
    ship_view_position(view, ship->pos.vx, ship->pos.vy, ship->pos.vz);
    ship_effect_rotation((MATRIX *)view, view, ship->angle[0], ship->angle[1], ship->angle[2]);
    int16_t angles[2];
    ship_airbrake_angles(ship, angles);
    ship_matrix_euler(&race->models.slots[index * 3 + 1].local, 0, angles[0], 0);
    ship_matrix_euler(&race->models.slots[index * 3 + 2].local, 0, angles[1], 0);
    race_model_update(&game->gte, &race->models.slots[index * 3]);
    if (!race_split_screen && ship_racer_type_zero_mode_one(race_racers, index)) {
        const int16_t tilt = (int32_t)((uint32_t)rsin(race->models.phases[index] * 8) << 9) >> 16;
        for (unsigned side = 0; side < 2; ++side) {
            int32_t point[3];
            race_ship_point(game, node, ship, ship->bounds[side].vx, ship->bounds[side].vy,
                            (int16_t)(tilt + ship->bounds[side].vz), point);
            memcpy(&race->ship_tips[side][index].vx, point, sizeof point);
        }
    }
    int32_t origin[3];
    race_ship_point(game, node, ship, ship->origin.vx, ship->origin.vy, ship->origin.vz, origin);
    memcpy(ship->trail_center_bytes, origin, sizeof origin);
    const uint8_t *color = &race_ship_face(race, ship)->tint_bytes[4];
    uint32_t tint;
    if (race_phase == 1 && index == (unsigned)race_replay_target_index) {
        tint = ship_asset_u32(color) & 0xffffffu;
    } else {
        uint8_t rgb[4] = {color[0], color[1], color[2], 0};
        ship_colour(ship, race->wrecks[index], race->models.phases[index], race->timing.ticks, rgb);
        tint = ship_asset_u32(rgb);
        ship_model_queue_push(&game->game_renderer, &race->model_queue,
                              race->models.slots[selected * 3 + 1].model, 1, tint, owner ? owner + 1 : 0);
        ship_model_queue_push(&game->game_renderer, &race->model_queue,
                              race->models.slots[selected * 3 + 2].model, 1, tint, owner ? owner + 2 : 0);
    }
    ship_model_queue_push(&game->game_renderer, &race->model_queue, node, 1, tint, owner);
}

/* Record the resident exterior and its articulated parts in world space.
 * Live motion deltas cannot move a pose with PAL view/projection baked in. */
static void scene_ship_full(ShipGame *game, unsigned index)
{
    ShipGameRace *race = &game->race;
    const Ship *ship = &race_ships[index];
    const unsigned selected = race_ship_visual_index(race, ship, index);
    const bool ghost = race_phase == 1 && index == (unsigned)race_replay_target_index;
    const uint8_t *color = &race_ship_face(race, ship)->tint_bytes[4];
    uint8_t rgb[4] = { color[0], color[1], color[2], 0 }, later[4] = { color[0], color[1], color[2], 0 };

    if (!ghost) {
        ship_colour(ship, race->wrecks[index], race->models.phases[index], race->timing.ticks, rgb);
        /* PAL 2X-8X: the cloak (flags_ec 0x10000) and status pulses ramp to the
         * next update's phase (to be validated). Tick-driven steps keep this update's tick. */
        if (!ship_scene_classic)
            ship_colour(ship, race->wrecks[index], (int16_t)(race->models.phases[index] + !race_countdown_state.halt),
                        race->timing.ticks, later);
    }
    uint32_t tint, next;
    tint = ship_asset_u32(rgb);
    next = ship_asset_u32(later);
    next |= 1u << 24;

    MATRIX parent;
    ViewObject scratch;
    ship_effect_rotation(&parent, &scratch, ship->angle[0], ship->angle[1], ship->angle[2]);
    int16_t angles[2];
    ship_airbrake_angles(ship, angles);
    /* Only the resident ship's brakes are articulated by race_ship_full.
     * The cloak preview has a remapped hull, not cloaked brake materials. */
    const unsigned parts = !ghost && selected == index ? 3u : 1u;
    for (unsigned part = 0; part < parts; part++) {
        const ShipRaceSlot *slot = &race->models.slots[selected * 3 + part];
        SceneInstance instance = { .owner = SCENE_OWNER_SHIP + index * 4 + part, .mode = SCENE_MODEL_ORIENTED,
            .translation = { ship->pos.vx, ship->pos.vy, ship->pos.vz } };
        if (!part) {
            for (unsigned k = 0; k < 9; k++) instance.rotation[k] = parent.m[k / 3][k % 3];
        } else {
            MATRIX local, product;
            ship_matrix_euler(&local, 0, angles[part - 1], 0);
            for (unsigned a = 0; a < 3; a++) {
                int64_t offset = 0;
                for (unsigned k = 0; k < 3; k++) offset += (int64_t)parent.m[a][k] * slot->world.t[k];
                instance.translation[a] += (int32_t)(offset >> 12);
                for (unsigned k = 0; k < 3; k++)
                    product.m[a][k] = (parent.m[a][0] * slot->world.m[0][k] +
                        parent.m[a][1] * slot->world.m[1][k] + parent.m[a][2] * slot->world.m[2][k]) >> 12;
            }
            for (unsigned a = 0; a < 3; a++)
                for (unsigned k = 0; k < 3; k++)
                    instance.rotation[a * 3 + k] = (product.m[a][0] * local.m[0][k] +
                        product.m[a][1] * local.m[1][k] + product.m[a][2] * local.m[2][k]) >> 12;
        }
        if (ship_scene_classic)
            ship_game_classic_detail(&slot->model->list, &instance, &tint, 5);
        else
            ship_game_model_detail(&slot->model->list, &instance, &tint, &(ShipModelLater){ .color = next });
    }
}

static void race_ship_distant(ShipGame *game, unsigned index)
{
    ShipGameRace *race = &game->race;
    Ship *ship = &race_ships[index];
    ObjectHeader *node = race->models.pulses[index];
    ViewObject *view = (ViewObject *)node->transform;
    ship_view_position(view, ship->pos.vx, ship->pos.vy, ship->pos.vz);
    ship_effect_rotation((MATRIX *)view, view, ship->angle[0], ship->angle[1], ship->angle[2]);
    const int16_t tilt = (int32_t)((uint32_t)rsin(race->models.phases[index] * 8) << 9) >> 16;
    for (unsigned side = 0; side < 2; ++side) {
        int32_t point[3];
        race_ship_point(game, node, ship, ship->bounds[side].vx, ship->bounds[side].vy,
                        (int16_t)(tilt + ship->bounds[side].vz), point);
        memcpy(&race->ship_tips[side][index].vx, point, sizeof point);
    }
    int32_t origin[3];
    race_ship_point(game, node, ship, ship->origin.vx, ship->origin.vy, ship->origin.vz, origin);
    memcpy(ship->trail_center_bytes, origin, sizeof origin);
    const uint8_t *color = &race_ship_face(race, ship)->tint_bytes[4];
    uint32_t tint;
    /* The classic queue retains the node, not a copy of its materials.
     * Retail restores the pulse's ordinary palette before it is drawn.
     * Its texture bank does not have the full hull's alternate CLUTs. */
    if (race_phase == 1) {
        tint = ship_asset_u32(color) & 0xffffffu;
    } else {
        uint8_t rgb[4] = {color[0], color[1], color[2], 0};
        ship_colour(ship, race->wrecks[index], race->models.phases[index], race->timing.ticks, rgb);
        tint = ship_asset_u32(rgb);
    }
    ship_model_queue_push(&game->game_renderer, &race->model_queue, node, 1, tint,
                          ship_scene_classic_full ? SHIP_MODEL_QUEUE_ONLY :
                          ship_scene_classic ? SCENE_OWNER_SHIP + index * 4 : 0);
}

static void race_ship_cockpit(ShipGame *game, unsigned index, ViewCamera *camera, bool record)
{
    ShipGameRace *race = &game->race;
    Ship *ship = &race_ships[index];
    ObjectHeader *node = race->models.cockpit;
    int32_t position[3] = {ship->pos.vx, ship->pos.vy, ship->pos.vz};
    const int32_t up[3] = {ship->lateral_x, ship->lateral_y, ship->lateral_z};
    for (unsigned i = 0; i < 3; ++i) {
        position[i] += (up[i] * race->cockpit_offsets[3]) >> 12;
        position[i] += (ship->up_axis[i] * race->cockpit_offsets[4]) >> 12;
        position[i] += (ship->dir[i] * race->cockpit_offsets[5]) >> 12;
    }
    ViewObject *view = (ViewObject *)node->transform;
    ship_view_position(view, position[0], position[1], position[2]);
    ship_effect_rotation((MATRIX *)view, view, ship->angle[0] + race->cockpit_offsets[0],
                          ship->angle[1] + race->cockpit_offsets[1], ship->angle[2] + race->cockpit_offsets[2]);
    TrackFace *face = race_ship_face(race, ship);
    uint8_t *color = &face->tint_bytes[4];
    if (!(face->flags & 0x2a)) memcpy(race->cockpit_color, color, 3);
    else memcpy(color, race->cockpit_color, 3);
    if (ship->cls == 5) {
        const uint32_t tint = color[0] | (uint32_t)color[1] << 8 | (uint32_t)color[2] << 16;
        const bool live = record && !ship_scene_classic && (game->motion_players & (1u << index));
        if (live) {
            SceneInstance instance = { .owner = SCENE_OWNER_SHIP + index * 4 + 3, .mode = SCENE_MODEL_ORIENTED,
                .translation = { view->x, view->y, view->z } };
            const MATRIX *pose = (const MATRIX *)view;
            for (unsigned k = 0; k < 9; k++) instance.rotation[k] = pose->m[k / 3][k % 3];
            ship_game_model_detail(&node->list, &instance, &tint, NULL);
        }
        ship_model_queue_push(&game->game_renderer, &race->model_queue, node, 1, tint,
                              record && !live ? SCENE_OWNER_SHIP + index * 4 + 3 : 0);
    } else {
        if (node->list.vertex_count >= 171) {
            fprintf(stderr, "[G] unbacked cockpit hull vertices: 801384b4\n");
            abort();
        }
        ShipHull hull = {.vertices = (const int16_t *)node->list.table,
            .sections = (const uint8_t *)node->list.records, .transform = view,
            .light = (const MATRIX *)view, .vertex_last = node->list.vertex_count,
            .section_count = (uint16_t)node->list.count, .workspace = race->hull_workspace};
        if (record) {
            SceneInstance instance = { .owner = SCENE_OWNER_SHIP + index * 4 + 3, .mode = SCENE_MODEL_HULL,
                .translation = { view->x, view->y, view->z } };
            for (unsigned i = 0; i < 9; i++) instance.rotation[i] = hull.light->m[i / 3][i % 3];
            if (ship_scene_model_begin(&instance, hull.vertices, hull.vertex_last + 1))
                hull.observe = ship_scene_model_face;
        }
        ship_effect_hull(&game->renderer, &hull, camera, color);
        if (hull.observe) ship_scene_model_end();
    }
    ship_model_place(&game->gte, ship, race->models.slots[index * 3].model);
}

void ship_game_race_view_ships(ShipGame *game, int32_t view)
{
    ShipGameRace *race = &game->race;
    const Racer *racer = &race_racers[view];
    const unsigned near_mask = racer->local_view_slot == 1 ? 1 : 16;
    const unsigned far_mask = racer->local_view_slot == 1 ? 2 : 32;
    /* Only the independent director camera can lift a hull away from its driving pose. */
    const bool director = race->director && !ship_scene_classic;
    int32_t first = -1, second = -1, best = 0x895440, next = 0x895440;
    for (unsigned i = 0; i < game->entry.entrant_count; ++i) {
        const int32_t index = race->grid_order[i];
        if ((unsigned)index >= 14) {
            fprintf(stderr, "[G] unbacked ship presentation index %d: 801303d0\n", index);
            abort();
        }
        Ship *ship = &race_ships[index];
        if (!(ship->flags_ec & 0x8000) && index != racer->ship_index) {
            const int32_t distance = ship->camera_distance_sq;
            if (distance < best) { best = distance; first = index; }
            else if (distance < next) { next = distance; second = index; }
        }
        if (!race_countdown_state.halt)
            race->models.phases[index] = (int16_t)((uint16_t)race->models.phases[index] + 1u);
        const bool presentation = !(ship->flags_ec & 0x10000) || index == view;
        const bool record = ship_scene_on && presentation &&
            ((ship_scene_classic && !ship_scene_classic_full) ||
            ((!(ship->flags_ec & 0x8000) || ship_racer_type_zero(race_racers, index)) &&
            ship_scene_in_range(ship->pos.vx, ship->pos.vy, ship->pos.vz)));
        const bool wreck_on_track = race->wrecks[index] > 0 && !(ship->flags & 0x10);
        /* Keep the director hull in world space on both sides of takeoff. */
        const bool world_pose = game->motion_step.count > 1 || wreck_on_track || director;
        bool classic_full = false;
        if (presentation && (ship->view_mask & near_mask)) {
            if (ship->view_mask & far_mask) {
                if (ship->flags & 0x10000) {
                    if (race_racers[index].f39c !=
                        (void (*)(ViewCamera *, Racer *))(void (*)(void))ship_camera_reverse)
                        race_ship_cockpit(game, (unsigned)index, racer->camera,
                                          ship_scene_on && index == racer->ship_index);
                } else {
                    race_ship_full(game, (unsigned)index, record && (ship_scene_classic || !world_pose));
                    classic_full = true;
                }
            } else race_ship_distant(game, (unsigned)index);
        }
        const bool hide_own = race->playback_mode != 2 && index == view && (ship->flags & 0x10004) == 4;
        /* Full replaces only the distant pulse and omitted exteriors. Keep
         * a queued close ship's exact PAL transform and submission order. */
        const bool exterior = ship_scene_classic ? ship_scene_classic_full && !classic_full && !hide_own :
            classic_full ? world_pose : !hide_own;
        if (record && exterior && !(ship->flags & 0x10000)) {
            scene_ship_full(game, (unsigned)index);
            if (!ship_scene_classic && wreck_on_track)
                ship_scene_ship_contact(SCENE_SHIP_FLOOR, (unsigned)index, race_ship_face(race, ship),
                                        race->circuit.circuit.points);
            else if (director && race->wrecks[index] <= 0) {
                const TrackFace *faces[SCENE_DIRECTOR_FLOORS];
                const unsigned count = director_floors(race, ship, faces);
                ship_scene_director_road(index, faces, count, race->circuit.circuit.points);
            }
        }
        if (record && !hide_own && !(ship->flags & 0x10000)) {
            /* The walls of its section and the neighbouring ones. */
            const Section *around[3] = {ship->section->prev, ship->section, ship->section->next};
            for (unsigned s = 0; s < 3; ++s) {
                if (!around[s]) continue;
                const TrackFace *faces = &race->circuit.circuit.faces[around[s]->face];
                for (int32_t k = 0; k < around[s]->face_count; ++k)
                    if (!(faces[k].flags & 1))
                        ship_scene_ship_contact(SCENE_SHIP_WALL, (unsigned)index, &faces[k],
                                                race->circuit.circuit.points);
            }
        }
        ship_model_place(&game->gte, ship, race->models.slots[index * 3].model);
    }
    ship_sound_engine_auxiliary(&game->sound, &game->spatial, &game->sound_geometry,
                                view != race_primary_racer_index, first, second,
                                race_countdown_state.halt, (ShipSoundPhase){0, 0});
}

/* Empty retail AI setup, followed by 800f52dc's track/cheat shadow gate. */
void ship_game_race_view_shadows(ShipGame *game)
{
    ship_ai_setup();
    ShipGameRace *race = &game->race;
    if (race->effects_update.debris_enabled || race_cheat_flags.boosted_handling) return;
    race->effects.camera = race->active_camera;
    race->effects.dither = game->display.dither_enabled;
    const bool stepped = ship_scene_classic && !game->frame.classic_pal && game->presentation_steps > 1;
    const ShipShadowEffects shadows = {
        .shadows = race->shadows, .circuit = &race->circuit.circuit,
        .racers = race_racers, .active = race_active_racer,
        .order = race->grid_order, .phase = race->models.phases,
        .count = game->entry.entrant_count, .buffer = game->frame.index,
        .enabled = game->display.dither_bits, .phase_step = !race_countdown_state.halt,
        .classic_grid = stepped,
    };
    if (stepped) {
        ship_scene_classic_runs(game->renderer.ot, SCENE_CLASSIC_MIDDLE);
        ship_scene_classic_mark(game->renderer.ot);
    }
    ship_effect_shadows(&race->effects, &shadows, race_ships);
    if (stepped) ship_scene_classic_mark(game->renderer.ot);
}
