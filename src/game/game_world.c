/* Derived from ag3-decomp; game-code notice: src/game/UPSTREAM_NOTICE. */
#include "game_renderer_internal.h"
#include "scene_record.h"
#include <string.h>
#include <stdlib.h>
extern const u8 triangle_subdivision_levels[32], triangle_subdivision_vertex_indices[36];
/* R: the inputs ship_game_camera_matrix and the track draw read, as they read
 * them; the geometry offset is the one SetGeomOffset left in the GTE. */
static void scene_camera(const ShipGameRenderer *game, const ViewCamera *camera)
{
    const TransformObject *root=(const TransformObject *)camera->object->rotation;
    while(root->parent)root=root->parent;
    const MATRIX *rotation=(const MATRIX *)root;
    const Gte *gte=game->renderer->gte;
    ShipSceneCamera scene={
        .geometry={(int16_t)((int32_t)gte_read_ctrl(gte,24)>>16),(int16_t)((int32_t)gte_read_ctrl(gte,25)>>16)},
        .position={camera->object->x,camera->object->y,camera->object->z},
        .aspect=game->aspect,.screen=game->screen,.distance=game->distance,
    };
    for(unsigned i=0;i<9;++i)scene.rotation[i]=rotation->m[i/3][i%3];
    ship_scene_camera(&scene);
}

static void strip_points(const TrackFace *face, const TrackFace *previous, int32_t index[4])
{
    index[0] = previous ? previous->point[0] : face->point[3];
    index[1] = face->point[0];
    index[2] = previous ? previous->point[1] : face->point[2];
    index[3] = face->point[1];
}

static void verify_strip(const ShipGameRenderer *game, const Circuit *c, const Section *section,
                        unsigned selector, bool visible, const POLY_FT4 *witness)
{
    const TrackFace *previous = NULL;
    const ShipTrackVertex *work = game->renderer->track_workspace;
    for (unsigned i = 0; i < (unsigned)section->face_count; i++) {
        const TrackFace *face = &c->faces[section->face + i];
        int32_t index[4];
        strip_points(face, previous, index);
        previous = face;
        int32_t xyz[4][3];
        for (unsigned k = 0; k < 4; k++) {
            const TrackPoint *point = &c->points[index[k]];
            xyz[k][0] = point->vx; xyz[k][1] = point->vy; xyz[k][2] = point->vz;
        }
        const ShipTrackVertex *v[4] = { work + i * 2, work + i * 2 + 2, work + i * 2 + 1, work + i * 2 + 3 };
        uint32_t xy[4];
        int common = 15;
        bool near = false;
        for (unsigned k = 0; k < 4; k++) {
            xy[k] = (uint16_t)v[k]->sx | (uint32_t)(uint16_t)v[k]->sy << 16;
            common &= v[k]->outside;
            near |= v[k]->depth < 125;
        }
        /* Unsubdivided, unclipped strips have a direct packet witness. */
        if (witness && visible && selector <= 1 && !common && !near) {
            xy[0] = psyz_prim_get32(PSYZ_PRIM_AT(witness, x0)); xy[1] = psyz_prim_get32(PSYZ_PRIM_AT(witness, x1));
            xy[2] = psyz_prim_get32(PSYZ_PRIM_AT(witness, x2)); xy[3] = psyz_prim_get32(PSYZ_PRIM_AT(witness, x3));
            witness++;
        }
        for (unsigned k = 0; k < 4; k++) ship_scene_world_projection(xyz[k], xy[k], "track strip");
    }
}

static void record_object(const TrackObject *object, unsigned index)
{
    const SceneInstance instance = { .mode = SCENE_MODEL_WORLD, .owner = SCENE_OWNER_TRACK + index,
        .translation = {object->x, object->y, object->z} };
    if (ship_scene_classic) ship_game_classic_detail(&object->list, &instance, NULL, 20);
    else ship_game_model_detail(&object->list, &instance, NULL, NULL);
}

/* The loader owns the section graph, retail lists and object table.
 * Flatten both track topologies once in Full submission order. Bind by
 * index, never by a pointer into the race heap. */
typedef struct {
    uint32_t id, revision, triangle, owner;
    int32_t point[4];
} WorldBinding;

static struct {
    WorldBinding *bindings;
    size_t *section_start;
    int32_t (*xyz)[4][3];
    SceneDraw *triangles;
    size_t count, triangle_count;
    uint32_t revision;
} inventory;

static void prepare_track(const ShipCircuitResources *resources)
{
    const uint32_t revision = ship_scene_geometry_revision();
    if (inventory.revision == revision) return;
    if (!inventory.revision) {
        inventory.xyz = calloc(inventory.count, sizeof *inventory.xyz);
        inventory.triangles = calloc(inventory.triangle_count, sizeof *inventory.triangles);
        if ((!inventory.xyz && inventory.count) || (!inventory.triangles && inventory.triangle_count)) abort();
    }
    for (size_t i = 0; i < inventory.count; ++i) {
        WorldBinding *binding = &inventory.bindings[i];
        const bool strip = binding->id < SCENE_MESH_BATCH;
        if (!strip && !inventory.revision) {
            const unsigned slot = binding->id - SCENE_MESH_BATCH;
            const ShipRenderTriangle *t = &resources->batches[slot / 32].triangles[slot % 32].triangle;
            SceneDraw *draw = &inventory.triangles[binding->triangle];
            *draw = ship_circuit_triangle_material(t);
            draw->batch_flags = t->flags;
        }
        for (unsigned k = 0; k < (strip ? 4u : 3u); ++k) {
            if (inventory.revision && ship_scene_point_revision[binding->point[k]] <= inventory.revision) continue;
            binding->revision = revision;
            const TrackPoint *p = &resources->circuit.points[binding->point[k]];
            inventory.xyz[i][k][0] = p->vx;
            inventory.xyz[i][k][1] = p->vy;
            inventory.xyz[i][k][2] = p->vz;
        }
    }
    inventory.revision = revision;
}

static void prepare_objects(const void *context)
{
    const ShipCircuitResources *resources = context;
    for (size_t i = 0; i < resources->object_count; ++i) record_object(resources->objects[i], i);
}

void ship_game_world_load(const ShipCircuitResources *resources)
{
    free(inventory.bindings);
    free(inventory.section_start);
    free(inventory.xyz);
    free(inventory.triangles);
    memset(&inventory, 0, sizeof inventory);
    const Circuit *c = &resources->circuit;
    size_t count = 0;
    for (int j = 0; j < c->section_count; ++j)
        count += c->sections[j].face_count + (resources->batches ? resources->batches[j].count : 0);
    if (count) {
        inventory.bindings = calloc(count, sizeof *inventory.bindings);
        if (!inventory.bindings) abort();
    }
    inventory.section_start = calloc((size_t)c->section_count + 1, sizeof *inventory.section_start);
    if (!inventory.section_start) abort();
    for (int j = 0; j < c->section_count; ++j) {
        inventory.section_start[j] = inventory.count;
        const Section *section = &c->sections[j];
        for (int i = 0; i < section->face_count; ++i) {
            const TrackFace *face = &c->faces[section->face + i];
            WorldBinding *binding = &inventory.bindings[inventory.count++];
            binding->id = SCENE_MESH_STRIP + (section->face + i) * 2 + (i == 0);
            strip_points(face, i ? face - 1 : NULL, binding->point);
            for (unsigned k = 0; k < 4; ++k)
                if ((unsigned)binding->point[k] >= (unsigned)c->point_count) abort();
        }
        if (!resources->batches) continue;
        const ShipCircuitBatch *batch = &resources->batches[j];
        for (unsigned i = 0; i < batch->count; ++i) {
            const ShipRenderTriangle *t = &batch->triangles[i].triangle;
            if (!t->visible) continue;
            WorldBinding *binding = &inventory.bindings[inventory.count++];
            binding->id = SCENE_MESH_BATCH + j * 32 + i;
            binding->triangle = inventory.triangle_count++;
            const u32 *owner = batch->triangles[i].owner_frame;
            if (owner) {
                size_t n = 0;
                while (n < resources->object_count && (const void *)resources->objects[n] != owner) ++n;
                /* Unlisted owners cannot be selected by a retail camera. */
                binding->owner = n + 1;
            }
            for (unsigned k = 0; k < 3; ++k)
                binding->point[k] = (const TrackPoint *)(const void *)t->point[k] - c->points;
        }
    }
    inventory.section_start[c->section_count] = inventory.count;
    if (ship_scene_eager_world()) {
        prepare_track(resources);
        ship_scene_prepare_scenery(prepare_objects, resources);
    }
}

static void record_section(const ShipGameRenderer *game, unsigned section, unsigned selector,
                           const uint32_t *visible)
{
    for (size_t i = inventory.section_start[section]; i < inventory.section_start[section + 1]; ++i) {
        const WorldBinding *binding = &inventory.bindings[i];
        const TrackFace *face = NULL;
        const SceneDraw *triangle = NULL;
        if (binding->id < SCENE_MESH_BATCH) {
            face = &game->circuit->circuit.faces[binding->id / 2];
            const unsigned flip = !!(face->flags & 4);
            ship_scene_track_bank(2 * face->texture_index + flip, game->banks[face->texture_index][flip].bytes);
        } else {
            if (ship_scene_classic && !ship_scene_classic_full && binding->owner) {
                const unsigned id = binding->owner - 1;
                if (id >= game->circuit->object_count || !(visible[id / 32] & (1u << (id % 32)))) continue;
            }
            triangle = &inventory.triangles[binding->triangle];
        }
        ship_scene_track(inventory.count, i, binding->id, binding->revision, inventory.xyz[i],
                         selector, face, triangle);
    }
}

static void record_radius(const ShipGameRenderer *game, const uint32_t *visible)
{
    const Circuit *c = &game->circuit->circuit;
    for (int32_t i = 0; i < c->section_count; ++i) {
        const Section *section = &c->sections[i];
        if (!ship_scene_in_range(section->pos[0], section->pos[1], section->pos[2])) continue;
        record_section(game, i, 0, NULL);
    }
    for (size_t i = 0; i < game->circuit->object_count; ++i) {
        const TrackObject *object = game->circuit->objects[i];
        if (visible && (visible[i / 32] & (1u << (i % 32)))) continue;
        if (ship_scene_in_range(object->x, object->y, object->z)) record_object(object, i);
    }
}

static void record_sections(const ShipGameRenderer *game, const u16 *words, int count, const uint32_t *visible)
{
    const Circuit *c = &game->circuit->circuit;
    uint32_t recorded[(1024 + 7 + 31) / 32] = {0};
    for (int i = 0; i < count; ++i) {
        const unsigned word = words[i], start = word & 1023, n = ((word >> 10) & 7) + 1;
        for (unsigned j = start; j < start + n; ++j) {
            if (!ship_scene_classic || ship_scene_classic_full) {
                const uint32_t bit = UINT32_C(1) << (j % 32);
                if (!ship_scene_classic && (recorded[j / 32] & bit)) continue;
                recorded[j / 32] |= bit;
            }
            record_section(game, j, word >> 13, visible);
        }
    }
    if (!ship_scene_classic_full) return;
    /* Keep the exact selector and order for every authored strip. Only
     * append the missing sections, at native coarse detail. */
    for (int j = 0; j < c->section_count; ++j) {
        if ((unsigned)j / 32 < sizeof recorded / sizeof *recorded && (recorded[j / 32] & (1u << (j % 32))))
            continue;
        record_section(game, j, 0, visible);
    }
    for (size_t i = 0; i < game->circuit->object_count; ++i) {
        const TrackObject *object = game->circuit->objects[i];
        if (visible[i / 32] & (1u << (i % 32))) continue;
        record_object(object, i);
    }
}

/* Do not rerun ship_game_visibility or ship_game_render_world. Their stamps,
 * transforms, ordering tables and GTE state belong to the next game update. */
static void select_world(const ShipGameRenderer *game, const ShipWorldSample *sample, bool observed)
{
    prepare_track(game->circuit);
    const bool selectors = ship_scene_classic || ship_scene_original_distance();
    const Circuit *c = &game->circuit->circuit;
    const u16 *words = sample->section->visibility_lists[sample->direction];
    const int count = sample->section->visibility_counts[sample->direction];
    /* Section object indices are signed halfwords, often shared by neighbours. */
    uint32_t visible[(INT16_MAX + 1) / 32];
    memset(visible, 0, (game->circuit->object_count + 31) / 32 * sizeof *visible);
    for (int i = 0; i < count; ++i) {
        const unsigned word = words[i], start = word & 1023, n = ((word >> 10) & 7) + 1;
        if (start + n > (unsigned)c->section_count) abort();
        if (!(word >> 13)) continue;
        for (unsigned j = start; j < start + n; ++j) {
            const Section *section = &c->sections[j];
            for (int k = section->object_count - 1; k >= 0; --k) {
                const unsigned index = section->objects[k];
                if (index >= game->circuit->object_count) abort();
                const uint32_t bit = UINT32_C(1) << (index % 32);
                if (visible[index / 32] & bit) continue;
                visible[index / 32] |= bit;
                const TrackObject *object = game->circuit->objects[index];
                if (!observed && ship_scene_in_range(object->x, object->y, object->z))
                    record_object(object, index);
            }
        }
    }
    if (selectors) record_sections(game, words, count, visible);
    else record_radius(game, visible);
}

static void record_sample(const void *context, const ShipWorldSample *sample)
{
    const ShipGameRenderer *game = context;
    if (ship_scene_classic || ship_scene_original_distance()) {
        select_world(game, sample, false);
    } else {
        prepare_track(game->circuit);
        record_radius(game, NULL);
    }
}

static bool radius_changed(const ShipCircuitResources *resources, const int32_t from[3], const int32_t to[3])
{
    if (!memcmp(from, to, 3 * sizeof *from)) return false;
    for (int i = 0; i < resources->circuit.section_count; ++i) {
        const Section *s = &resources->circuit.sections[i];
        if (ship_scene_in_range_at(from, s->pos[0], s->pos[1], s->pos[2]) !=
            ship_scene_in_range_at(to, s->pos[0], s->pos[1], s->pos[2])) return true;
    }
    for (size_t i = 0; i < resources->object_count; ++i) {
        const TrackObject *o = resources->objects[i];
        if (ship_scene_in_range_at(from, o->x, o->y, o->z) != ship_scene_in_range_at(to, o->x, o->y, o->z))
            return true;
    }
    return false;
}

void ship_game_sample_world(const ShipGameRenderer *game, uint32_t serial, unsigned view,
                            const ViewCamera *camera, bool override, const int32_t eye[3])
{
    const ShipWorldSample *last = ship_scene_world_sample(serial, view);
    if (!last) return;
    ShipWorldSample sample = {.section = camera->section, .eye = {eye[0], eye[1], eye[2]}};
    if (ship_scene_original_distance() || ship_scene_classic) {
        sample.direction = override ? 2 : ship_game_camera_direction(game->circuit, camera);
        if (last->section == sample.section && last->direction == sample.direction) return;
    } else if (!radius_changed(game->circuit, last->eye, eye)) return;
    ship_scene_world_replace(view, &sample, record_sample, game);
}

void ship_game_render_world(ShipGameRenderer *game, ViewCamera *camera)
{
    s32 slot=-1;
    if(camera==game->cameras[0])slot=0;
    if(camera==game->cameras[1])slot=1;
    if(slot<0)return;
    game->frame|=slot;
    ship_game_camera_matrix(game,(TransformObject *)camera->object->rotation);
    if(ship_scene_on)scene_camera(game,camera);
    Section *view=camera->section;unsigned direction=game->directions[slot];
    if(direction>=3)abort();
    const u16 *words=view->visibility_lists[direction];s16 count=view->visibility_counts[direction];
    Circuit *c=&game->circuit->circuit;ShipRenderer *renderer=game->renderer;
    /* Only the diagnostic needs to observe retail model submission. */
    const bool observe = ship_scene_on && ship_scene_check_projection();
    if (ship_scene_classic) {
        ship_scene_classic_frustum(renderer);
        ship_scene_classic_runs(renderer->ot, SCENE_CLASSIC_EARLY);
    }
    if (ship_scene_on) ship_scene_world_begin(view, direction);
    for(s16 i=0;i<count;++i){
        u16 word=words[i];unsigned start=word&0x3ff,n=((word>>10)&7)+1,selector=word>>13;
        if(start+n>(u32)c->section_count)abort();
        renderer->translation[0]=camera->object->x;renderer->translation[1]=camera->object->y;renderer->translation[2]=camera->object->z;
        for(unsigned j=0;j<n;++j){const Section *section=&c->sections[start+j];
            const POLY_FT4 *packet=renderer->quads;
            const bool visible=ship_renderer_track(renderer,(const ShipTrackPoint *)c->points,(const ShipTrackFace *)c->faces,
                section->face,section->face_count,selector,(const u8 *)game->banks);
            if (ship_scene_check_projection()) {
                const uint64_t timer = ship_scene_time();
                verify_strip(game,c,section,selector,visible,packet);
                ship_scene_timed(timer);
            }
        }
    }
    for(s16 i=0;i<count;++i){
        u16 word=words[i];if(!(word>>13))continue;
        unsigned start=word&0x3ff,n=((word>>10)&7)+1;
        for(unsigned j=0;j<n;++j){const Section *section=&c->sections[start+j];
            for(s32 k=section->object_count-1;k>=0;--k){
                s16 index=section->objects[k];if(index<0 || (size_t)index>=game->circuit->object_count)abort();
                TrackObject *object=game->circuit->objects[index];if(ship_track_object_stamp(object)==game->frame)continue;
                object->view->x=object->x;object->view->y=object->y;object->view->z=object->z;
                ShipModelSettings settings={.depth_bias=20,.track_space=true,.translation={
                    (u32)camera->object->x+(u32)object->x,(u32)camera->object->y+(u32)object->y,
                    (u32)camera->object->z+(u32)object->z}};
                const int32_t origin[3] = {object->x, object->y, object->z};
                const bool record = observe && ship_scene_in_range(object->x, object->y, object->z);
                ship_game_model(game, &object->list, NULL, &settings,
                                record ? SCENE_OWNER_TRACK + (unsigned)index : SHIP_MODEL_QUEUE_ONLY, origin, NULL);
                ship_track_object_set_stamp(object, game->frame);
            }
        }
    }
    memcpy(renderer->triangle_workspace->subdivision, triangle_subdivision_levels, 32);
    memcpy(renderer->triangle_workspace->indices, triangle_subdivision_vertex_indices, 36);
    renderer->clip->mode=2;renderer->clip->depth_bias=20;renderer->clip->count=3;
    for(s16 i=0;i<count;++i){
        u16 word=words[i];unsigned start=word&0x3ff,n=((word>>10)&7)+1;
        renderer->translation[0]=camera->object->x;renderer->translation[1]=camera->object->y;renderer->translation[2]=camera->object->z;
        for (unsigned j = start; j < start + n; ++j) {
            ship_circuit_draw_batch(&game->circuit->batches[j], renderer, game->frame, word >> 13);
        }
    }
    if (ship_scene_on) {
        const uint64_t timer = ship_scene_time();
        select_world(game, &(ShipWorldSample){.section = view, .direction = direction}, observe);
        ship_scene_world_end();
        ship_scene_timed(timer);
    }
    if (ship_scene_classic) ship_scene_classic_mark(renderer->ot);
    game->frame&=~3u;
}
