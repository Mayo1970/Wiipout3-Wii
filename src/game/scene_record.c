/* R's recorder; see scene_record.h. */
#include "scene_record.h"
#include "cpu_profile.h"
#include "gte_native.h"
#include "asset.h"
#include "billboard_shape.h"

#include "wipe/link.h"
#include "wipe/model_record.h"

#include <stdio.h>
#include "ship_abort.h"
#include <string.h>
#include <time.h>

bool ship_scene_on;
ShipCpuProfile ship_cpu_profile;

typedef struct {
    ShipWorldSample sample;
    size_t first, end;
} WorldSpan;

typedef struct {
    uint8_t *bytes;
    size_t used, cap;
    uint32_t serial, views, generation;
    int16_t display[4];
    bool skipped_draw;
    ShipClassicPicture classic;
    bool ui, classic_replay;
    SceneClassicSkyBank *sky_bank;
    uint32_t sky_generation;
    uint32_t banks[SCENE_TRACK_BANKS / 32];
    struct StaticWorld *resident;
    bool full_world;
    WorldSpan world[SCENE_RACE_PLAYERS];
    bool world_changed;
} SceneBuffer;

/* Closed scenes wait in queue order for the display; the frame queue holds
 * at most 8 commands, so at most 8 scenes wait. */
enum { SCENE_WAITING = 8 };

static SceneBuffer open_scene, waiting[SCENE_WAITING];

/* Recorder-private. The template never changes after first use: an older
 * queued view may still need it on reset. A wave carries its own vertices. */
enum { TRACK_USE = UINT16_MAX };
typedef struct {
    SceneMesh mesh;
    SceneDraw draw;
} TrackTemplate;
typedef struct {
    uint32_t slot;
    uint16_t bank, pulse;
    uint8_t rgb[3], selector;
} TrackKey;
typedef struct {
    SceneHeader head;
    TrackKey key;
    uint32_t revision;
} TrackUse;

/* A queued picture can outlive the circuit, or be the first one delivered
 * after a link reset. Keep immutable scenery snapshots until both let go. */
typedef struct StaticWorld {
    unsigned refs;
    TrackTemplate *track;
    SceneEffect *billboards;
    SceneBuffer models;
    uint32_t offsets[INT16_MAX];
} StaticWorld;
static StaticWorld *world;
static bool sent_objects[INT16_MAX];
static SceneBuffer sent_draws;

static void release_world(StaticWorld *w)
{
    if (w && !--w->refs) {
        free(w->track);
        free(w->billboards);
        free(w->models.bytes);
        free(w);
    }
}
static unsigned waiting_first, waiting_count;
static bool open_partial;         /* recording began inside the open scene */
static bool camera_set;
static bool ui_set;
static bool overlay_field;
static uint8_t overlay_layout;
static unsigned overlay_count;
static ShipSceneCamera camera;
static uint8_t hud_flags;
static int64_t draw_distance;
bool ship_scene_classic;
bool ship_scene_classic_full;
bool ship_scene_classic_live;
static uint32_t next_serial = 1;
static uint32_t sent_serial;      /* the scene whose records the window holds */
static bool reset_pending;
static bool failed;
static char failure[96];
static uint32_t dropped;
static uint64_t record_ns;
static uint32_t generation = 1, geometry_revision = 1, sent_generation, projection_checks;
static bool sent_classic_sky;
static const ShipOrderingTag *classic_ot;
static uintptr_t classic_before[SCENE_CLASSIC_BUCKETS];
/* Ordered, disjoint spans of packets owned by a live producer. A single
 * patched packet keeps its slot in the retained ordering table. */
typedef struct { uintptr_t first, end; uint32_t patch; } ClassicSpan;
static ClassicSpan *classic_spans;
static size_t span_count, span_capacity;
static unsigned classic_flares;
static bool classic_live_view, classic_full_view; /* frame submission can follow the race draw */
static bool check_projection;
static Gte projection_gte;
static struct { SceneMesh mesh; uint32_t last_scene; } sent_meshes[SCENE_MESH_LIMIT];
static uint16_t track_pulses[SCENE_MESH_BATCH / 2];
static bool sent_banks[SCENE_TRACK_BANKS];
static SceneBuffer publication;
static SceneBuffer published_models;
/* One-based byte offsets survive arena growth. Chains retain hash collisions. */
static uint32_t model_buckets[1024];
static uint32_t model_count;
static size_t model_start, instance_at;
static uint32_t model_xy[SCENE_MODEL_VERTICES];
static SceneEffectCamera effect_camera, trail_camera;
static bool effect_camera_set, trail_model;
static int32_t trail_anchor[3];
static int16_t trail_xyz[SCENE_MODEL_VERTICES][3];
static uint32_t exhaust_face, exhaust_layer, trail_face;
static const int32_t *exhaust_offset;
static uint16_t mirror[SCENE_VRAM_W * SCENE_VRAM_H];
/* Gaps come from the mirror, not from pixels G drew there since. */
static struct { uint16_t lo, hi; } dirty[SCENE_VRAM_H];
static bool textures_dirty;

uint64_t ship_scene_time(void)
{
    if (!ship_cpu_profile.enabled) return 0;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

void ship_scene_timed(uint64_t start)
{
    if (!start) return;
    const uint64_t now = ship_scene_time(), elapsed = now - start;
    record_ns += elapsed;
    ship_cpu_record(now, elapsed);
}

/* A scene larger than the link carries stops the machine at the next
 * field; the records written so far stay as they are. */
static void *scene_append(SceneBuffer *scene, size_t bytes)
{
    if (failed) return NULL;
    if (scene->used + bytes > LINK_MAX_SCENE) {
        failed = true;
        snprintf(failure, sizeof failure, "a scene over %u bytes", LINK_MAX_SCENE);
        return NULL;
    }
    if (scene->used + bytes > scene->cap) {
        size_t cap = scene->cap ? scene->cap * 2 : 4096;
        while (cap < scene->used + bytes) cap *= 2;
        uint8_t *grown = realloc(scene->bytes, cap);
        if (!grown) {
            fprintf(stderr, "[G] out of memory recording a scene\n");
            abort();
        }
        scene->bytes = grown;
        scene->cap = cap;
    }
    void *at = scene->bytes + scene->used;
    scene->used += bytes;
    return at;
}

/* Resolve the queued model from its snapshot, not the live asset. Identical
 * geometry (including repeated clones and bird poses) shares a resident id. */
static uint32_t publish_model(const SceneModel *snapshot)
{
    const uint8_t *data = (const uint8_t *)(snapshot + 1);
    const size_t bytes = snapshot->head.bytes - sizeof *snapshot;
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < bytes; i++) hash = (hash ^ data[i]) * 16777619u;
    uint32_t *bucket = &model_buckets[hash % (sizeof model_buckets / sizeof *model_buckets)];
    for (uint32_t link = *bucket; link;) {
        const uint32_t *key = (const void *)(published_models.bytes + link - 1);
        const SceneModel *model = (const void *)(key + 2);
        if (*key == hash && model->head.type == snapshot->head.type && model->head.bytes == snapshot->head.bytes &&
            model->vertices == snapshot->vertices && !memcmp(model + 1, data, bytes))
            return model->id;
        link = key[1];
    }
    void *wire = scene_append(&publication, snapshot->head.bytes);
    const uint32_t link = (uint32_t)published_models.used + 1;
    uint32_t *key = scene_append(&published_models, 2 * sizeof *key + snapshot->head.bytes);
    if (!key || !wire) return 0;
    *key = hash;
    key[1] = *bucket;
    *bucket = link;
    SceneModel *model = (void *)(key + 2);
    memcpy(model, snapshot, snapshot->head.bytes);
    model->id = model_count++;
    memcpy(wire, model, model->head.bytes);
    return model->id;
}

void ship_scene_texture(const uint16_t *vram, int x, int y, int w, int h)
{
    const uint64_t start = ship_scene_time();
    for (int dx = 0; dx < w;) {
        int left = (x + dx) & (SCENE_VRAM_W - 1);
        int count = SCENE_VRAM_W - left;
        if (count > w - dx) count = w - dx;
        for (int dy = 0; dy < h; dy++) {
            int row = (y + dy) & (SCENE_VRAM_H - 1);
            size_t at = (size_t)row * SCENE_VRAM_W + left;
            memcpy(mirror + at, vram + at, (size_t)count * 2);
            if (!dirty[row].hi || left < dirty[row].lo) dirty[row].lo = left;
            if (left + count > dirty[row].hi) dirty[row].hi = left + count;
        }
        dx += count;
    }
    textures_dirty = true;
    ship_scene_timed(start);
}

static void publish_texture(unsigned x, unsigned y, unsigned w, unsigned h)
{
    size_t pixels = (size_t)w * h * 2, aligned = (pixels + 3) & ~(size_t)3;
    SceneTexture *tex = scene_append(&publication, sizeof *tex + aligned);
    if (!tex) return;
    *tex = (SceneTexture){ .head = { SCENE_TEXTURE, 0, sizeof *tex + aligned },
                           .x = x, .y = y, .w = w, .h = h };
    uint8_t *out = (uint8_t *)(tex + 1);
    for (unsigned row = 0; row < h; row++)
        memcpy(out + (size_t)row * w * 2, mirror + (size_t)(y + row) * SCENE_VRAM_W + x, (size_t)w * 2);
    if (aligned != pixels) memset(out + pixels, 0, aligned - pixels);
}

uint32_t ship_scene_point_revision[UINT16_MAX + 1];

void ship_scene_circuit(void)
{
    if (++generation == 0) abort();
    release_world(world);
    world = NULL;
    geometry_revision = 1;
    memset(ship_scene_point_revision, 0, sizeof ship_scene_point_revision);
    memset(track_pulses, 0, sizeof track_pulses);
}

void ship_scene_geometry_changed(const TrackFace *floor)
{
    if (++geometry_revision == 0) abort();
    /* Also track edits while presentation is disabled: it can resume
     * after the wave has moved on or restored the original floor. */
    ship_scene_point_revision[(uint16_t)floor->point[0]] = geometry_revision;
    ship_scene_point_revision[(uint16_t)floor->point[3]] = geometry_revision;
    ship_scene_point_revision[(uint16_t)floor[1].point[0]] = geometry_revision;
}

void ship_scene_track_pulse(unsigned face, uint16_t pulse)
{
    if (face < SCENE_MESH_BATCH / 2) track_pulses[face] = pulse;
}

bool ship_scene_original_distance(void)
{
    return draw_distance >= SCENE_DRAW_ORIGINAL;
}

bool ship_scene_in_range_at(const int32_t eye[3], int32_t x, int32_t y, int32_t z)
{
    if (draw_distance >= SCENE_DRAW_ALL) return true;
    const int64_t offset[3] = { (int64_t)x + eye[0], (int64_t)y + eye[1], (int64_t)z + eye[2] };
    uint64_t squared = 0;
    for (unsigned a = 0; a < 3; a++) {
        if (offset[a] < -draw_distance || offset[a] > draw_distance) return false;
        squared += offset[a] * offset[a];
    }
    return squared <= (uint64_t)(draw_distance * draw_distance);
}

bool ship_scene_in_range(int32_t x, int32_t y, int32_t z)
{
    return camera_set && ship_scene_in_range_at(camera.position, x, y, z);
}

void ship_scene_track_bank(uint32_t id, const uint8_t *tiles)
{
    const uint32_t mask = 1u << (id % 32);
    if (open_scene.banks[id / 32] & mask) return;
    const bool classic = ship_scene_classic;
    const size_t bytes = classic ? sizeof(SceneClassicTrackBank) : sizeof(SceneTrackBank);
    SceneTrackBank *out = scene_append(&open_scene, bytes);
    if (!out) return;
    open_scene.banks[id / 32] |= mask;
    out->head = (SceneHeader){ SCENE_TRACK_BANK, 0, bytes };
    out->bank = id;
    /* The asset and wire tiles are six little-endian halfwords in the same
     * order. R only consumes the 4x4 tiles. Do not ship coarse tiles to R. */
    _Static_assert(sizeof(SceneTextureTile) == 12, "track material layout");
    memcpy(out->tile, tiles + SCENE_TRACK_COARSE_TILES * sizeof(SceneTextureTile), sizeof out->tile);
    if (classic) {
        SceneClassicTrackBank *all = (void *)out;
        memcpy(all->coarse, tiles, sizeof all->coarse);
    }
}

static SceneDraw track_draw(const TrackTemplate *base, const TrackKey *key)
{
    SceneDraw draw = base->draw;
    if (draw.mesh < SCENE_MESH_BATCH) {
        draw.bank = key->bank;
        draw.strip_selector = key->selector;
        draw.pad_pulse = key->pulse;
        for (unsigned k = 0; k < 4; ++k) memcpy(draw.color[k], key->rgb, 3);
    } else if (ship_scene_classic) {
        draw.batch_selector = key->selector;
    }
    return draw;
}

void ship_scene_track(size_t count, size_t slot, uint32_t id, uint32_t revision,
                      const int32_t xyz[4][3], unsigned selector, const TrackFace *face,
                      const SceneDraw *triangle)
{
    if (id >= SCENE_MESH_SKY) abort();
    TrackKey key = {.slot = slot, .selector = selector};
    if (face) {
        key.bank = 2 * face->texture_index + !!(face->flags & 4);
        key.pulse = track_pulses[id / 2];
        memcpy(key.rgb, face->tint_bytes, 3);
    }
    StaticWorld *w = open_scene.resident;
    if (w && !w->track) {
        w->track = calloc(count, sizeof *w->track);
        if (!w->track) abort();
    }
    TrackTemplate local;
    TrackTemplate *base = w ? &w->track[slot] : &local;
    if (!w || !base->mesh.revision) {
        base->mesh = (SceneMesh){.head = {SCENE_MESH, 0, sizeof(SceneMesh)},
            .id = id, .generation = generation, .revision = revision};
        memcpy(base->mesh.xyz, xyz, sizeof base->mesh.xyz);
        base->draw = face ? (SceneDraw){.corners = 4, .flags = SCENE_DRAW_TEXTURED |
            (face->flags & 1 ? SCENE_DRAW_FLOOR : 0)} : *triangle;
        if (!face && !ship_scene_classic) base->draw.batch_flags = 0;
        base->draw.head = (SceneHeader){SCENE_TRACK, 0, sizeof(SceneDraw)};
        base->draw.mesh = id;
    }
    if (!w) {
        ship_scene_draw(id, xyz, track_draw(base, &key));
        return;
    }
    const size_t extra = revision != base->mesh.revision &&
        memcmp(base->mesh.xyz, xyz, sizeof base->mesh.xyz) ? sizeof base->mesh.xyz : 0;
    TrackUse *use = scene_append(&open_scene, sizeof *use + extra);
    if (!use) return;
    *use = (TrackUse){.head = {TRACK_USE, 0, sizeof *use + extra}, .key = key, .revision = revision};
    if (extra) memcpy(use + 1, xyz, extra);
}

void ship_scene_draw(uint32_t id, const int32_t xyz[4][3], SceneDraw draw)
{
    if (!camera_set) return;
    if (id >= SCENE_MESH_LIMIT) {
        failed = true;
        snprintf(failure, sizeof failure, "scene mesh id %u out of range", id);
        return;
    }
    /* Filter resident geometry at take: a queued scene can be dropped. */
    SceneMesh *mesh = scene_append(&open_scene, sizeof *mesh + sizeof draw);
    if (mesh) {
        *mesh = (SceneMesh){ .head = { SCENE_MESH, 0, sizeof *mesh }, .id = id, .generation = generation,
                             .revision = id < SCENE_MESH_SKY ? geometry_revision : 1 };
        memcpy(mesh->xyz, xyz, sizeof mesh->xyz);
        draw.head = (SceneHeader){ SCENE_TRACK, 0, sizeof draw };
        draw.mesh = id;
        if (id < SCENE_MESH_BATCH) draw.pad_pulse = track_pulses[id / 2];
        memcpy(mesh + 1, &draw, sizeof draw);
    }
}

static void load_rotation(Gte *g, unsigned base, const int16_t rotation[9])
{
    for (unsigned i = 0; i < 5; i++) {
        const uint32_t hi = i == 4 ? 0 : (uint16_t)rotation[2 * i + 1];
        gte_write_ctrl(g, base + i, (uint16_t)rotation[2 * i] | hi << 16);
    }
}

SceneEffectCamera ship_scene_effect_camera(const Gte *gte)
{
    SceneEffectCamera view = { .head = { SCENE_EFFECT_CAMERA, 0, sizeof view },
                               .screen = gte_read_ctrl(gte, 26) };
    for (unsigned i = 0; i < 5; i++) {
        uint32_t word = gte_read_ctrl(gte, i);
        view.rotation[2 * i] = word;
        if (i < 4) view.rotation[2 * i + 1] = word >> 16;
    }
    for (unsigned a = 0; a < 3; a++) view.translation[a] = gte_read_ctrl(gte, 5 + a);
    for (unsigned a = 0; a < 2; a++) view.geometry[a] = gte_read_ctrl(gte, 24 + a);
    return view;
}

void ship_scene_effect_verify(const SceneEffectCamera *view, const SceneEffect *effect,
                              const uint32_t *classic_xy, const char *site)
{
    if (!classic_xy || !ship_scene_check_projection()) return;
    Gte g = projection_gte;
    load_rotation(&g, 0, view->rotation);
    for (unsigned a = 0; a < 3; a++) gte_write_ctrl(&g, 5 + a, view->translation[a]);
    for (unsigned a = 0; a < 2; a++) gte_write_ctrl(&g, 24 + a, view->geometry[a]);
    gte_write_ctrl(&g, 26, view->screen);

    const bool billboard = effect->kind == SCENE_EFFECT_BILLBOARD;
    if (billboard || effect->kind == SCENE_EFFECT_FAN) {
        const int32_t *point = billboard ? effect->billboard.anchor : effect->sprite.anchor;
        int32_t xy[4][2];
        if (billboard)
            ship_billboard_shape(effect->billboard.width, effect->billboard.height,
                (int32_t)effect->billboard.turn - effect->billboard.captured_roll,
                effect->billboard.captured_aspect, xy);
        for (unsigned a = 0; a < 3; a++)
            gte_write_data(&g, 9 + a, (int16_t)(billboard ? point[a] >> 1 : point[a]));
        gte_execute(&g, SHIP_GTE_RTIRTR);
        int32_t anchor[3];
        for (unsigned a = 0; a < 3; a++) anchor[a] = gte_read_data(&g, 9 + a);
        ship_gte_vector(&g, 0, 0, 0, 0);
        gte_write_ctrl(&g, 7, anchor[2]);
        for (unsigned k = 0; k < effect->corners; k++) {
            for (unsigned a = 0; a < 2; a++) {
                uint32_t p = (uint32_t)anchor[a] + (uint32_t)(billboard ? xy[k][a] : effect->sprite.offset[k][a]);
                gte_write_ctrl(&g, 5 + a, billboard ? p : (uint32_t)(int32_t)(int16_t)p);
            }
            gte_execute(&g, SHIP_GTE_RTPS);
            ship_scene_projection(gte_read_data(&g, 14), classic_xy[k], site);
        }
        return;
    }
    const bool pixel = effect->kind == SCENE_EFFECT_PIXELS;
    for (unsigned k = 0; k < (pixel ? 1u : effect->corners); k++) {
        const int32_t *p = pixel ? effect->sprite.anchor : effect->xyz[k];
        ship_gte_vector(&g, 0, p[0], p[1], p[2]);
        gte_execute(&g, SHIP_GTE_RTPS);
        ship_scene_projection(gte_read_data(&g, 14), classic_xy[k], site);
    }
}

/* PAL 2X-8X: the substep block (ship_scene_step_begin) and the open scene's
 * stepped scope (ship_scene_effects_stepped). */
static SceneBuffer step_block;
static SceneBuffer *effect_target = &open_scene;
static uint32_t step_phase;
static bool effects_stepped, step_saved_camera_set, step_saved_effect_set;
static ShipSceneCamera step_saved_camera;
static SceneEffectCamera step_saved_effect_camera;

static bool record_effect_camera(const SceneEffectCamera *view)
{
    if (effect_camera_set && !memcmp(&effect_camera, view, sizeof *view)) return true;
    SceneEffectCamera *out = scene_append(effect_target, sizeof *out);
    if (!out) return false;
    *out = effect_camera = *view;
    effect_camera_set = true;
    return true;
}

void ship_scene_exhaust_begin(unsigned ship, unsigned layer)
{
    exhaust_layer = SCENE_EFFECT_KEY_EXHAUST | ((ship * SCENE_EXHAUST_LAYERS + layer) << 20);
    exhaust_face = 0;
    exhaust_offset = NULL;
}

void ship_scene_exhaust_begin_at(unsigned ship, unsigned layer, const int32_t offset[3])
{
    ship_scene_exhaust_begin(ship, layer);
    exhaust_offset = offset;
}

void ship_scene_exhaust_end(void)
{
    exhaust_layer = 0;
    exhaust_offset = NULL;
}

void ship_scene_effect(const SceneEffectCamera *view, const SceneEffect *effect,
                       const uint32_t *classic_xy, const char *site)
{
    if (!camera_set) return;
    const uint64_t start = ship_scene_time();
    if (!record_effect_camera(view)) {
        ship_scene_timed(start);
        return;
    }
    const size_t bytes = effect->space & (SCENE_EFFECT_WALL | SCENE_EFFECT_PARTICLE) ? sizeof *effect
                                                                                   : SCENE_EFFECT_BASE_BYTES;
    SceneEffect *out = scene_append(effect_target, bytes);
    if (out) {
        memcpy(out, effect, bytes);
        out->head = (SceneHeader){ SCENE_EFFECT, 0, bytes };
        if (exhaust_layer) out->motion_key = exhaust_layer | exhaust_face++;
        if (exhaust_offset) {
            out->space |= SCENE_EFFECT_SOCKET;
            const bool points = out->kind == SCENE_EFFECT_POLY || out->kind == SCENE_EFFECT_LINE;
            for (unsigned k = 0; k < (points ? out->corners : 1); ++k) {
                int32_t *xyz = points ? out->xyz[k] : out->sprite.anchor;
                for (unsigned a = 0; a < 3; ++a) xyz[a] = (uint32_t)xyz[a] + (uint32_t)exhaust_offset[a];
            }
        }
        if (effects_stepped && effect_target == &open_scene) out->space |= SCENE_EFFECT_STEPPED;
    }
    ship_scene_timed(start);
    ship_scene_effect_verify(view, effect, classic_xy, site);
}

/* Track objects have a circuit-stable pose and primitives. Their packed
 * Classic and expanded R snapshots share a lifetime, not a byte format. */
static bool reuse_scenery(const SceneInstance *pose)
{
    const unsigned index = pose->owner - SCENE_OWNER_TRACK;
    if (!open_scene.resident || pose->mode != SCENE_MODEL_WORLD || index >= INT16_MAX ||
        !open_scene.resident->offsets[index]) return false;
    SceneHeader *ref = scene_append(&open_scene, sizeof *ref);
    if (ref) *ref = (SceneHeader){SCENE_SCENERY_REF, index, sizeof *ref};
    return true;
}

static void retain_scenery(const SceneInstance *pose, size_t start)
{
    StaticWorld *w = open_scene.resident;
    const unsigned index = pose->owner - SCENE_OWNER_TRACK;
    if (!w || pose->mode != SCENE_MODEL_WORLD || index >= INT16_MAX) return;
    if (!w->offsets[index]) {
        const size_t bytes = open_scene.used - start;
        w->offsets[index] = w->models.used + 1;
        void *dst = scene_append(&w->models, bytes);
        if (!dst) return;
        memcpy(dst, open_scene.bytes + start, bytes);
    }
    open_scene.used = start;
    SceneHeader *ref = scene_append(&open_scene, sizeof *ref);
    if (ref) *ref = (SceneHeader){SCENE_SCENERY_REF, index, sizeof *ref};
}

void ship_scene_classic_model(const SceneInstance *pose, const ShipModel *model, const ShipModelSettings *settings,
                             const MATRIX *world)
{
    if (!camera_set || reuse_scenery(pose)) return;
    if (!model->vertex_count || model->vertex_count > SCENE_MODEL_VERTICES) abort();
    unsigned count = 0;
    size_t bytes = 0;
    while (count < model->primitive_count) {
        const unsigned kind = model->primitives[bytes];
        if (!kind || kind > 8) break;
        bytes += ship_model_stride[kind];
        count++;
    }
    if (!count) return;
    const size_t pairs = (model->vertex_count + 1) / 2 * sizeof *model->vertices;
    /* Trails are rewritten every PAL frame. They belong to this scene,
     * not the resident mesh dictionary for the lifetime of the circuit. */
    const bool transient = !pose->owner || (pose->owner >> 16) == (SCENE_OWNER_TRAIL >> 16);
    const size_t draw_bytes = sizeof(SceneClassicInstance) + (world ? sizeof(SceneClassicBasis) : 0) +
                              (transient ? pairs : 0) + bytes;
    const size_t start = open_scene.used;
    uint8_t *p = scene_append(&open_scene, (transient ? 0 : sizeof(SceneModel)+pairs) + draw_bytes);
    if (!p) return;
    if (!transient) {
        SceneModel *mesh = (void *)p;
        *mesh = (SceneModel){.head={SCENE_CLASSIC_MODEL, 0, sizeof *mesh+pairs}, .vertices=model->vertex_count};
        memcpy(mesh+1,model->vertices,pairs);
        p += mesh->head.bytes;
    }
    SceneClassicInstance *inst = (void *)p;
    *inst = (SceneClassicInstance){.pose=*pose, .primitives=count, .depth_bias=settings->depth_bias,
        .tint=settings->color, .tinted=settings->override_color, .has_world=world!=NULL,
        .inline_vertices=transient ? model->vertex_count : 0};
    inst->pose.head = (SceneHeader){SCENE_CLASSIC_INSTANCE, 0, draw_bytes};
    p += sizeof *inst;
    if (world) {
        SceneClassicBasis *basis=(void *)p;
        memcpy(basis->rotation,world->m,sizeof basis->rotation);
        basis->pad=0;
        memcpy(basis->position,world->t,sizeof basis->position);
        p+=sizeof *basis;
    }
    if (transient) {
        inst->pose.mesh=UINT32_MAX;
        memcpy(p,model->vertices,pairs);
        p+=pairs;
    }
    memcpy(p,model->primitives,bytes);
    retain_scenery(pose, start);
}

bool ship_scene_model_begin(const SceneInstance *instance, const int16_t *packed, unsigned vertices)
{
    if (!camera_set || !instance->owner) return false;
    if (!check_projection && reuse_scenery(instance)) return false;
    if (!vertices || vertices > SCENE_MODEL_VERTICES) {
        failed = true;
        snprintf(failure, sizeof failure, "model owner %u: %u vertices", instance->owner, vertices);
        return false;
    }
    const uint64_t start = ship_scene_time();
    trail_model = (instance->owner & 0xffff0000u) == SCENE_OWNER_TRAIL;
    int16_t (*xyz)[3];
    if (trail_model) {
        const unsigned layer = (instance->owner & 0xffffu) * SCENE_EXHAUST_LAYERS + SCENE_EXHAUST_RIBBON;
        trail_face = SCENE_EFFECT_KEY_EXHAUST | (layer << 20);
        trail_camera = (SceneEffectCamera){ .head = { SCENE_EFFECT_CAMERA, 0, sizeof trail_camera },
            .geometry = { camera.geometry[0] * 65536, camera.geometry[1] * 65536 }, .screen = camera.screen };
        for (unsigned a = 0; a < 3; a++)
            trail_anchor[a] = (uint32_t)instance->translation[a] + camera.position[a];
        xyz = trail_xyz;
    } else {
        const size_t padded = (vertices * 6u + 3u) & ~3u;
        model_start = open_scene.used;
        instance_at = model_start + sizeof(SceneModel) + padded;
        SceneModel *mesh = scene_append(&open_scene, sizeof *mesh + padded + sizeof *instance);
        if (!mesh) {
            ship_scene_timed(start);
            return false;
        }
        *mesh = (SceneModel){ .head = { SCENE_MODEL, 0, sizeof *mesh + padded }, .vertices = vertices };
        xyz = (void *)(mesh + 1);
        if (vertices & 1) ((int16_t *)(void *)(mesh + 1))[vertices * 3] = 0;
        memcpy(open_scene.bytes + instance_at, instance, sizeof *instance);
    }
    for (unsigned i = 0; i < vertices; i++) {
        const int16_t *p = packed + i * 3;
        xyz[i][0] = p[i & 1 ? 1 : 0];
        xyz[i][1] = p[i & 1 ? 2 : 1];
        xyz[i][2] = p[i & 1 ? 0 : 2];
    }
    ship_scene_timed(start);
    if (check_projection && !trail_model && instance->mode != SCENE_MODEL_ORIENTED) {
        Gte g = projection_gte;
        if (instance->mode == SCENE_MODEL_RESOLVED) {
            load_rotation(&g, 0, instance->rotation);
            for (unsigned a = 0; a < 3; a++) gte_write_ctrl(&g, 5 + a, instance->translation[a]);
        } else if (instance->mode == SCENE_MODEL_HULL) {
            load_rotation(&g, 8, instance->rotation);
        }
        for (unsigned i = 0; i < vertices; i++) {
            int32_t point[3] = { xyz[i][0], xyz[i][1], xyz[i][2] };
            if (instance->mode == SCENE_MODEL_HULL) {
                ship_gte_vector(&g, 0, point[0], point[1], point[2]);
                gte_execute(&g, SHIP_GTE_LLV0);
                for (unsigned a = 0; a < 3; a++) point[a] = gte_read_data(&g, 9 + a);
            }
            if (instance->mode != SCENE_MODEL_RESOLVED) {
                for (unsigned a = 0; a < 3; a++) {
                    const uint32_t relative = (uint32_t)camera.position[a] + (uint32_t)instance->translation[a] + (uint32_t)point[a];
                    point[a] = instance->mode == SCENE_MODEL_WORLD ? relative >> 1 : relative;
                }
            }
            ship_gte_vector(&g, 0, point[0], point[1], point[2]);
            gte_execute(&g, SHIP_GTE_RTPS);
            model_xy[i] = gte_read_data(&g, 14);
        }
    }
    return true;
}

void ship_scene_model_face(const SceneModelFace *face, const uint32_t *classic_xy)
{
    if (trail_model) {
        SceneEffect effect = { .kind = SCENE_EFFECT_POLY, .corners = face->corners,
                               .flags = face->flags & ~(SCENE_DRAW_RAMP | SCENE_DRAW_FADE), .tpage = 1u << 5,
                               .space = SCENE_EFFECT_SOCKET };
        /* Match corresponding PAL faces by topology. Ribbons with substep
         * samples use fresh records and do not look up these keys. */
        effect.motion_key = trail_face;
        for (unsigned k = 0; k < face->corners; k++) {
            effect.motion_key |= (uint32_t)(face->indices[k] & 31u) << (k * 5);
            for (unsigned a = 0; a < 3; a++)
                effect.xyz[k][a] = trail_xyz[face->indices[k]][a] + (uint32_t)trail_anchor[a];
        }
        memcpy(effect.color, face->color, sizeof effect.color);
        ship_scene_effect(&trail_camera, &effect, NULL, "ship trail");
        return;
    }
    if (!classic_xy) {
        SceneModelFace *out = scene_append(&open_scene, sizeof *face);
        if (out) {
            *out = *face;
            const SceneInstance *instance = (const void *)(open_scene.bytes + instance_at);
            /* The checkpoint's untextured core is a light contribution,
             * like its textured shell. Black phases must not dim the road. */
            if ((instance->owner & 0xffff0000u) == SCENE_OWNER_MARKER &&
                (face->flags & (SCENE_DRAW_TEXTURED | SCENE_DRAW_SEMI)) == SCENE_DRAW_SEMI)
                out->tpage = 1u << 5;
        }
    }
    if (classic_xy && check_projection) {
        const SceneModel *mesh = (const void *)(open_scene.bytes + model_start);
        const SceneInstance *instance = (const void *)(open_scene.bytes + instance_at);
        static const char *const sites[] = { NULL, "track object", "ship", "droid", "route marker",
                                           "bird", "animation model", "weapon model" };
        const char *site = sites[instance->owner >> 16];
        for (unsigned i = 0; i < face->corners; i++) {
            if (face->indices[i] >= mesh->vertices) {
                failed = true;
                snprintf(failure, sizeof failure, "%s vertex %u outside %u", site, face->indices[i], mesh->vertices);
                return;
            }
            ship_scene_projection(model_xy[face->indices[i]], classic_xy[i], site);
        }
    }
}

void ship_scene_model_end(void)
{
    if (trail_model) return;
    if (open_scene.used == instance_at + sizeof(SceneInstance)) {
        open_scene.used = model_start;
        return;
    }
    SceneInstance *instance = (void *)(open_scene.bytes + instance_at);
    instance->head = (SceneHeader){ SCENE_INSTANCE, 0, open_scene.used - instance_at };
    retain_scenery(instance, model_start);
}

static SceneWallPlane face_plane(const TrackFace *face, const TrackPoint *points)
{
    const TrackPoint *p = &points[face->point[0]];
    return (SceneWallPlane){ {p->vx, p->vy, p->vz}, {face->normal.vx, face->normal.vy, face->normal.vz} };
}

void ship_scene_ship_contact(uint16_t type, unsigned ship, const TrackFace *face, const TrackPoint *points)
{
    if (!camera_set) return;
    SceneShipContact *out = scene_append(&open_scene, sizeof *out);
    if (!out) return;
    *out = (SceneShipContact){ .head = {type, 0, sizeof *out}, .ship = ship, .plane = face_plane(face, points) };
}

void ship_scene_director_road(unsigned ship, const TrackFace *const faces[], unsigned count, const TrackPoint *points)
{
    if (!camera_set) return;
    const uint32_t bytes = sizeof(SceneHeader) + count * sizeof(SceneWallPlane);
    SceneHeader *head = scene_append(&open_scene, bytes);
    if (!head) return;
    *head = (SceneHeader){ SCENE_DIRECTOR_ROAD, ship, bytes };
    SceneWallPlane *planes = (void *)(head + 1);
    for (unsigned i = 0; i < count; ++i) planes[i] = face_plane(faces[i], points);
}

void ship_scene_contact(uint32_t key, const SceneWallPlane *plane)
{
    if (!camera_set) return;
    SceneContact *out = scene_append(effect_target, sizeof *out);
    if (!out) return;
    *out = (SceneContact){ .head = {SCENE_CONTACT, 0, sizeof *out}, .key = key, .plane = *plane };
}

void ship_scene_floor_contacts(uint32_t key, const Section *section, const Circuit *circuit)
{
    if (!camera_set || !section || !circuit) return;
    /* Its section's and the neighbouring ones': the road it rides on. */
    const Section *around[3] = {section->prev, section, section->next};
    for (unsigned s = 0; s < 3; ++s) {
        if (!around[s]) continue;
        for (int32_t i = 0; i < around[s]->face_count; i++) {
            const TrackFace *face = &circuit->faces[around[s]->face + i];
            if (!(face->flags & 1)) continue;
            const SceneWallPlane plane = face_plane(face, circuit->points);
            ship_scene_contact(key, &plane);
        }
    }
}

void ship_scene_shadow(const SceneShadow *shadow)
{
    if (!camera_set) return;
    SceneShadow *out = scene_append(&open_scene, sizeof *out);
    if (!out) return;
    *out = *shadow;
    out->head = (SceneHeader){ SCENE_SHADOW, 0, sizeof *out };
}

void ship_scene_classic_sky(const GridPrimitiveSet *grid, const SVECTOR vertices[26][10], const uint32_t colors[64][8])
{
    if (open_scene.sky_generation == generation) return;
    SceneClassicSkyBank *bank=open_scene.sky_bank;
    if (!bank && !(open_scene.sky_bank=bank=malloc(sizeof *bank))) abort();
    bank->head=(SceneHeader){SCENE_CLASSIC_SKY_BANK,0,sizeof *bank};
    memcpy(bank->vertices,vertices,sizeof bank->vertices);
    memcpy(bank->colors,colors,sizeof bank->colors);
    for (unsigned i=0;i<SCENE_SKY_SECTORS;++i) {
        const POLY_FT4 *p=&grid->strip[i];
        SceneTextureTile *t=&bank->rim[i].tile;
        bank->rim[i].shade=psyz_prim_get32(PSYZ_PRIM_AT(p,r0));
        t->clut=p->clut; t->tpage=p->tpage;
        t->uv[0]=p->u0|p->v0<<8; t->uv[1]=p->u1|p->v1<<8;
        t->uv[2]=p->u2|p->v2<<8; t->uv[3]=p->u3|p->v3<<8;
    }
    open_scene.sky_generation=generation;
}

void ship_scene_sky(const SceneSky *sky)
{
    if (!camera_set) return;
    SceneSky *out = scene_append(&open_scene, sizeof *sky);
    if (out) *out = *sky;
}

void ship_scene_overlay_field(bool whole_field)
{
    overlay_field = whole_field;
}

void ship_scene_overlay_layout(uint8_t layout)
{
    overlay_layout = layout;
}

void ship_scene_overlay(const SceneOverlay *draw, const SceneEffectCamera *anchor_view)
{
    if (!camera_set && !overlay_field && !ui_set) return;
    const uint64_t start = ship_scene_time();
    if (anchor_view && !record_effect_camera(anchor_view)) {
        ship_scene_timed(start);
        return;
    }
    SceneOverlay *out = scene_append(&open_scene, sizeof *out);
    if (out) {
        ++overlay_count;
        *out = *draw;
        out->head = (SceneHeader){ anchor_view ? SCENE_ANCHORED_OVERLAY : SCENE_OVERLAY, 0, sizeof *out };
        if (overlay_field) out->space |= SCENE_OVERLAY_FIELD;
        out->layout = overlay_layout;
    }
    ship_scene_timed(start);
}

void ship_scene_hud_timing(uint8_t flags)
{
    hud_flags = flags;
}

void ship_scene_hud_digits(const SceneHudDigits *digits)
{
    if (!camera_set) return;
    const uint64_t start = ship_scene_time();
    SceneHudDigits *out = scene_append(&open_scene, sizeof *out);
    if (out) {
        ++overlay_count;
        *out = *digits;
        out->head = (SceneHeader){ SCENE_HUD_DIGITS, 0, sizeof *out };
        out->layout = overlay_layout;
    }
    ship_scene_timed(start);
}

void ship_scene_overlay_check(const SceneEffectCamera *view, const int16_t anchor[3],
                             uint32_t classic_xy, const char *site)
{
    SceneEffect witness = { .kind = SCENE_EFFECT_PIXELS,
                            .sprite.anchor = { anchor[0], anchor[1], anchor[2] } };
    ship_scene_effect_verify(view, &witness, &classic_xy, site);
}

bool ship_scene_check_projection(void)
{
    return camera_set && check_projection;
}

void ship_scene_projection(uint32_t expected, uint32_t actual, const char *site)
{
    projection_checks++;
    if (expected == actual || failed) return;
    failed = true;
    snprintf(failure, sizeof failure, "%s projection: recorded %08x, classic %08x", site, expected, actual);
}

void ship_scene_world_projection(const int32_t xyz[3], uint32_t actual, const char *site)
{
    uint16_t relative[3];
    for (unsigned a = 0; a < 3; a++)
        relative[a] = (uint16_t)(((uint32_t)xyz[a] + (uint32_t)camera.position[a]) >> 1);
    gte_write_data(&projection_gte, 0, relative[0] | (uint32_t)relative[1] << 16);
    gte_write_data(&projection_gte, 1, relative[2]);
    gte_execute(&projection_gte, 0x4a180001);
    ship_scene_projection(gte_read_data(&projection_gte, 14), actual, site);
}

static void scene_clear(SceneBuffer *scene)
{
    scene->used = 0;
    release_world(scene->resident);
    scene->resident = NULL;
    if (scene == &open_scene) overlay_count = 0;
    scene->classic.count = scene->classic.skies = 0;
    scene->views = 0;
    scene->serial = 0;
    scene->skipped_draw = false;
    scene->ui = false;
    scene->classic_replay = false;
    memset(scene->world, 0, sizeof scene->world);
    scene->world_changed = false;
    memset(scene->banks, 0, sizeof scene->banks);
}

static void waiting_clear(void)
{
    for (unsigned i = 0; i < waiting_count; i++) scene_clear(&waiting[(waiting_first + i) % SCENE_WAITING]);
    waiting_first = waiting_count = 0;
}

void ship_scene_enable(uint32_t distance)
{
    const bool classic = distance == SCENE_DRAW_CLASSIC || distance == SCENE_DRAW_CLASSIC_FULL;
    if (distance > SCENE_DRAW_ALL && distance != SCENE_DRAW_ORIGINAL && !classic) abort();
    const bool on = distance != 0;
    const bool bank_format_changed = classic != ship_scene_classic;
    ship_scene_classic = classic;
    ship_scene_classic_full = distance == SCENE_DRAW_CLASSIC_FULL;
    draw_distance = ship_scene_classic_full ? SCENE_DRAW_ALL : distance;
    if (on == ship_scene_on && !bank_format_changed) return;
    ship_scene_on = on;
    classic_ot = NULL;
    scene_clear(&open_scene);
    waiting_clear();
    if (bank_format_changed) {
        release_world(world);
        world = NULL;
    }
    camera_set = false;
    ui_set = false;
    open_partial = on;
    check_projection = on && getenv("SHIP3OUT_R_CHECK_PROJECTION") != NULL;
    if (on) ship_scene_reset();
}

void ship_scene_reset(void)
{
    reset_pending = true;
    sent_serial = 0;
    sent_generation = 0;
}

void ship_scene_classic_mark(const ShipOrderingTag *ot)
{
    if (classic_ot != ot) return;
    for (unsigned i=0;i<SCENE_CLASSIC_BUCKETS;++i) classic_before[i]=getaddr(ot+i);
}

void ship_scene_classic_mark_sky(const ShipOrderingTag *bucket)
{
    if (classic_ot && bucket==classic_ot+SCENE_CLASSIC_BUCKETS-1)
        classic_before[SCENE_CLASSIC_BUCKETS-1]=getaddr(bucket);
}

unsigned ship_scene_overlay_count(void)
{
    return overlay_count;
}

static void classic_span(uintptr_t first, uintptr_t end, uint32_t patch)
{
    if (first == end) return;
    size_t i = span_count;
    while (i && first < classic_spans[i-1].first) --i;
    if (!patch && i && !classic_spans[i-1].patch && classic_spans[i-1].end == first) {
        classic_spans[i-1].end = end;
        return;
    }
    if (span_count == span_capacity) {
        const size_t n = span_capacity ? span_capacity * 2 : 64;
        ClassicSpan *p = realloc(classic_spans, n * sizeof *p);
        if (!p) abort();
        classic_spans = p;
        span_capacity = n;
    }
    memmove(classic_spans+i+1, classic_spans+i, (span_count-i)*sizeof *classic_spans);
    classic_spans[i] = (ClassicSpan){first, end, patch};
    ++span_count;
}

void ship_scene_classic_replace(const void *first, const void *end)
{
    classic_span((uintptr_t)first, (uintptr_t)end, 0);
}

void ship_scene_classic_patch(const void *packet, unsigned kind, unsigned index)
{
    if (index > UINT16_MAX) abort();
    classic_span((uintptr_t)packet, (uintptr_t)packet+1, (index << 16) | (kind << 8));
}

/* A speed carry can need a wider number than the PAL command list.
 * Reserve those glyphs only in the presentation copy of the first FT4. */
void ship_scene_classic_digits(const void *packet, unsigned index, unsigned extra)
{
    ship_scene_classic_patch(packet, SCENE_PATCH_DIGIT | (extra << 6), index);
}

static uint32_t classic_descriptor(uintptr_t at, unsigned words)
{
    if (!span_count || at < classic_spans[0].first || at >= classic_spans[span_count-1].end) return words;
    size_t lo = 0, hi = span_count;
    while (lo+1 < hi) {
        const size_t mid = (lo+hi)/2;
        if (classic_spans[mid].first <= at) lo = mid;
        else hi = mid;
    }
    if (at >= classic_spans[lo].end) return words;
    return classic_spans[lo].patch ? classic_spans[lo].patch | words : 0;
}

/* Leave the original game OT intact. Only its presentation copy replaces
 * the projected stars, halos and discs at the live engine sockets. */
void ship_scene_classic_flare(unsigned ship, const uint8_t *first, const uint8_t *end)
{
    classic_flares |= 1u << ship;
    ship_scene_classic_replace(first, end);
}

void ship_scene_classic_glow(const SceneClassicGlow *glow)
{
    SceneClassicGlow *out = scene_append(&open_scene, sizeof *out);
    if (out) *out = *glow;
}

void ship_scene_classic_shadow(const SceneClassicShadow *grid)
{
    SceneClassicShadow *out = scene_append(&open_scene, sizeof *out);
    if (out) *out = *grid;
}

static void capture_runs(const ShipOrderingTag *ot, unsigned stage, SceneBuffer *target, bool scratch);

/* A zero-terminated presentation-only OT has no native patches or spans. */
void ship_scene_classic_extra(const ShipOrderingTag *ot)
{
    capture_runs(ot, SCENE_CLASSIC_MIDDLE, &open_scene, true);
}

void ship_scene_classic_runs(const ShipOrderingTag *ot, unsigned stage)
{
    if (stage==SCENE_CLASSIC_EARLY) {
        classic_ot=ot;
        span_count=classic_flares=0;
        classic_live_view=ship_scene_classic_live;
        classic_full_view=ship_scene_classic_full;
    }
    const bool scratch = stage == SCENE_CLASSIC_POOL && effect_target == &step_block;
    if (!scratch && ot!=classic_ot) return;
    capture_runs(ot, stage, scratch ? &step_block : &open_scene, scratch);
    if (!scratch) span_count = 0;
    if (stage==SCENE_CLASSIC_FINAL) classic_ot=NULL;
}

static void capture_runs(const ShipOrderingTag *ot, unsigned stage, SceneBuffer *target, bool scratch)
{
    for (unsigned i=0;i<SCENE_CLASSIC_BUCKETS;++i) {
        const size_t start=target->used;
        const uintptr_t stop=scratch ? 0 : stage!=SCENE_CLASSIC_EARLY ? classic_before[i] :
            (i ? (uintptr_t)(ot+i-1) : 0xffffff);
        uintptr_t at=getaddr(ot+i);
        while (at!=stop && at!=0xffffff) {
            const ShipOrderingTag *p=(const void *)at;
            const unsigned n=getlen(p);
            const uint32_t descriptor = scratch ? n : classic_descriptor(at, n);
            if (n && descriptor) {
                if (target->used==start && !scene_append(target,sizeof(SceneHeader))) return;
                uint32_t *words=scene_append(target,(n+1)*sizeof *words);
                if (!words) return;
                words[0]=descriptor;
                memcpy(words+1,p+1,n*sizeof *words);
            }
            at=getaddr(p);
        }
        if (target->used>start) {
            SceneHeader *h=(void *)(target->bytes+start);
            *h=(SceneHeader){SCENE_CLASSIC_RUN,i|(stage<<11),target->used-start};
        }
    }
}

void ship_scene_classic_frustum(const ShipRenderer *r)
{
    open_scene.classic_replay = true;
    SceneClassicFrustum *f = scene_append(&open_scene, sizeof *f);
    if (f) *f = (SceneClassicFrustum){.head = {SCENE_CLASSIC_FRUSTUM, 0, sizeof *f},
        .screen = r->screen, .horizontal = r->horizontal, .vertical = r->vertical,
        .near = r->near, .width = r->width, .height = r->height,
        .zsf3 = r->gte->zsf3, .zsf4 = r->gte->zsf4};
}

void ship_scene_camera(const ShipSceneCamera *view_camera)
{
    camera = *view_camera;
    camera_set = true;
    effect_camera_set = false;
    hud_flags = 0;
    if (check_projection) {
        int16_t m[9];
        for (unsigned i = 0; i < 9; i++)
            m[i] = i / 3 == 1 ? (int16_t)((int64_t)camera.rotation[i] * camera.aspect >> 8) : camera.rotation[i];
        load_rotation(&projection_gte, 0, m);
        gte_write_ctrl(&projection_gte, 7, camera.distance >> 1);
        gte_write_ctrl(&projection_gte, 24, (uint32_t)(uint16_t)camera.geometry[0] << 16);
        gte_write_ctrl(&projection_gte, 25, (uint32_t)(uint16_t)camera.geometry[1] << 16);
        gte_write_ctrl(&projection_gte, 26, camera.screen);
    }
}

void ship_scene_ui(void)
{
    ui_set = true;
}

bool ship_scene_view(const DRAWENV *environment, const uint8_t color[3], bool skip_world, bool skip_ui)
{
    if (!camera_set && !ui_set) return false;
    const uint64_t start = ship_scene_time();
    const bool ui = !camera_set;
    const ShipSceneCamera *c = ui ? &(ShipSceneCamera){0} : &camera;
    open_scene.ui = ui;
    ui_set = false;
    camera_set = false;
    SceneView *view = scene_append(&open_scene, sizeof *view);
    if (view) {
        *view = (SceneView){
            .head = { .type = SCENE_VIEW, .bytes = sizeof *view },
            .view = open_scene.views++,
            .clip = { environment->clip.x, environment->clip.y, environment->clip.w, environment->clip.h },
            .offset = { environment->ofs[0], environment->ofs[1] },
            .geometry = { c->geometry[0], c->geometry[1] },
            .clear_on = environment->isbg,
            .position = { c->position[0], c->position[1], c->position[2] },
            .aspect = c->aspect, .screen = c->screen, .distance = c->distance,
            .clear = { color[0], color[1], color[2] },
            .hud_flags = ui ? 0 : hud_flags,
            .classic_flares = !ui && ship_scene_classic ? classic_flares : 0,
            .classic_live = !ui && ship_scene_classic && classic_live_view,
            .classic_full = !ui && ship_scene_classic && classic_full_view,
        };
        memcpy(view->rotation, c->rotation, sizeof view->rotation);
    }
    overlay_count = 0;
    ship_scene_timed(start);
    const bool skip = view && !open_partial && (ui ? skip_ui : skip_world);
    open_scene.skipped_draw |= skip;
    return skip;
}

uint32_t ship_scene_retain_view(const OT_TYPE *tag, const ShipSkyProjection *sky, const GridPrimitiveSet *grid)
{
    SceneBuffer *scene = &open_scene;
    ShipClassicPicture *picture = &scene->classic;
    const SceneBuffer *prior = waiting_count ? &waiting[(waiting_first + waiting_count - 1) % SCENE_WAITING] : NULL;
    uint32_t source = 0;
    for (;;) {
        if (sky->pending && tag == (const OT_TYPE *)&grid->grid[0][0]) {
            if (picture->skies == 2) abort();
            picture->sky[picture->skies++] = (ShipClassicSky){picture->count, *sky, grid};
            if (isendprim(grid->strip_last)) break;
            tag = nextPrim(grid->strip_last);
            continue;
        }
        const size_t n = getlen(tag);
        if (n) {
            /* Trackside TV polygons use the previous display as a direct-color
             * texture. Its pixels are an input even when nobody asked for RGB. */
            const uint32_t *packet = (const uint32_t *)(tag + 1);
            const unsigned op = psyz_prim_get32(packet) >> 24;
            if (!source && prior && prior->skipped_draw && (op & 0xe4) == 0x24) {
                const unsigned index = 4 + ((op & 0x10) != 0);
                if (index < n) {
                    const unsigned page = psyz_prim_get32(packet + index) >> 16;
                    const int x = (page & 15) * 64, y = (page & 16) * 16;
                    if (((page >> 7) & 3) >= 2 && y == prior->display[1] &&
                        x < prior->display[0] + prior->display[2] && x + 256 > prior->display[0])
                        source = prior->serial;
                }
            }
            const size_t used = picture->count;
            if (used + n > picture->capacity) {
                size_t cap = picture->capacity ? picture->capacity * 2 : 4096;
                uint32_t *words = realloc(picture->words, cap * sizeof *words);
                if (!words) abort();
                picture->words = words;
                picture->capacity = cap;
            }
            memcpy(picture->words + used, tag + 1, n * sizeof(uint32_t));
            picture->count += n;
        }
        if (isendprim(tag)) break;
        tag = nextPrim(tag);
    }
    return source;
}

const ShipClassicPicture *ship_scene_picture(uint32_t serial, int origin[2], bool *skipped)
{
    for (unsigned i = 0; i < waiting_count; i++) {
        const SceneBuffer *scene = &waiting[(waiting_first + i) % SCENE_WAITING];
        if (scene->serial == serial) {
            origin[0] = scene->display[0];
            origin[1] = scene->display[1];
            *skipped = scene->skipped_draw;
            return &scene->classic;
        }
    }
    return NULL;
}

uint32_t ship_scene_close(const DISPENV *display)
{
    camera_set = false;
    ui_set = false;
    step_block.used = 0;
    step_phase = 0;
    if (open_partial || !open_scene.views) {
        open_partial = false;
        scene_clear(&open_scene);
        return 0;
    }
    if (waiting_count == SCENE_WAITING) {
        /* Never shown: the display went past it while the link was not
         * looking, which the queue's depth rules out. */
        scene_clear(&waiting[waiting_first]);
        waiting_first = (waiting_first + 1) % SCENE_WAITING;
        waiting_count--;
        dropped++;
    }
    SceneBuffer *slot = &waiting[(waiting_first + waiting_count++) % SCENE_WAITING];
    const SceneBuffer spare = *slot;
    *slot = open_scene;
    slot->serial = next_serial++;
    slot->generation = generation;
    slot->display[0] = display->disp.x;
    slot->display[1] = display->disp.y;
    slot->display[2] = display->disp.w;
    slot->display[3] = display->disp.h;
    open_scene = spare;
    scene_clear(&open_scene);
    return slot->serial;
}

void ship_scene_discard(void)
{
    camera_set = false;
    ui_set = false;
    open_partial = false;
    if (open_scene.used) dropped++;
    scene_clear(&open_scene);
}

void ship_scene_effects_stepped(bool on)
{
    effects_stepped = on;
}

ShipSceneCamera ship_scene_open_camera(void)
{
    return camera;
}

uint32_t ship_scene_open_view(void)
{
    return open_scene.views;
}

void ship_scene_step_begin(uint32_t phase)
{
    step_block.used = 0;
    step_phase = phase;
    effect_target = &step_block;
    step_saved_camera = camera;
    step_saved_camera_set = camera_set;
    step_saved_effect_camera = effect_camera;
    step_saved_effect_set = effect_camera_set;
}

void ship_scene_step_view(uint32_t view, const ShipSceneCamera *view_camera)
{
    camera = *view_camera;
    camera_set = true;
    effect_camera_set = false;
    SceneStepView *out = scene_append(&step_block, sizeof *out);
    if (out) *out = (SceneStepView){ { SCENE_STEP_VIEW, 0, sizeof *out }, view, step_phase };
}

void ship_scene_step_end(void)
{
    effect_target = &open_scene;
    camera = step_saved_camera;
    camera_set = step_saved_camera_set;
    effect_camera = step_saved_effect_camera;
    effect_camera_set = step_saved_effect_set;
}

const uint8_t *ship_scene_step_block(uint32_t phase, size_t *bytes)
{
    *bytes = 0;
    if (!phase || phase != step_phase || !step_block.used) return NULL;
    *bytes = step_block.used;
    return step_block.bytes;
}

static void retire_scenes(uint32_t shown)
{
    /* Scenes older than the one on display were shown already or never. */
    while (shown && waiting_count && waiting[waiting_first].serial < shown) {
        scene_clear(&waiting[waiting_first]);
        waiting_first = (waiting_first + 1) % SCENE_WAITING;
        waiting_count--;
    }
}

const char *ship_scene_defer(uint32_t shown)
{
    retire_scenes(shown);
    record_ns = 0;
    projection_checks = 0;
    return failed ? failure : NULL;
}

bool ship_scene_full_world(void)
{
    return !ship_scene_classic && draw_distance == SCENE_DRAW_ALL;
}

bool ship_scene_eager_world(void)
{
    const char *mode = getenv("SHIP3OUT_WORLD_PREPARE");
    return ship_scene_full_world() && mode && !strcmp(mode, "eager");
}

uint32_t ship_scene_geometry_revision(void)
{
    return geometry_revision;
}

static StaticWorld *current_world(void)
{
    if (!world) {
        world = calloc(1, sizeof *world);
        if (!world) abort();
        world->refs = 1;
    }
    return world;
}

SceneEffect *ship_scene_billboard_cache(size_t count, bool *initialize)
{
    StaticWorld *w = current_world();
    *initialize = !w->billboards;
    if (*initialize) {
        w->billboards = calloc(count, sizeof *w->billboards);
        if (!w->billboards) abort();
    }
    return w->billboards;
}

/* Warm the same dictionary used by first-use recording without touching
 * the loading screen, queue or publication state. */
void ship_scene_prepare_scenery(void (*record)(const void *), const void *context)
{
    const SceneBuffer saved = open_scene;
    const bool had_camera = camera_set, verify = check_projection;
    open_scene = (SceneBuffer){.resident = current_world()};
    camera_set = true;
    check_projection = false;
    record(context);
    free(open_scene.bytes);
    open_scene = saved;
    camera_set = had_camera;
    check_projection = verify;
}

void ship_scene_world_begin(const Section *section, unsigned direction)
{
    if (open_scene.views >= SCENE_RACE_PLAYERS) return;
    if ((draw_distance == SCENE_DRAW_ALL || ship_scene_original_distance()) && !open_scene.resident) {
        open_scene.resident = current_world();
        open_scene.full_world = draw_distance == SCENE_DRAW_ALL;
        ++world->refs;
    }
    WorldSpan *span = &open_scene.world[open_scene.views];
    span->first = open_scene.used;
    span->sample.section = section;
    span->sample.direction = direction;
    memcpy(span->sample.eye, camera.position, sizeof span->sample.eye);
    /* Either split view can be replaced before the first publication. */
    if (open_scene.views) memset(open_scene.banks, 0, sizeof open_scene.banks);
}

void ship_scene_world_end(void)
{
    if (open_scene.views < SCENE_RACE_PLAYERS)
        open_scene.world[open_scene.views].end = open_scene.used;
}

const ShipWorldSample *ship_scene_world_sample(uint32_t serial, unsigned view)
{
    if (!waiting_count || (draw_distance == SCENE_DRAW_ALL && !ship_scene_classic) ||
        view >= SCENE_RACE_PLAYERS) return NULL;
    const SceneBuffer *scene = &waiting[(waiting_first + waiting_count - 1) % SCENE_WAITING];
    if (scene->serial != serial || scene->generation != generation || view >= scene->views ||
        !scene->world[view].sample.section) return NULL;
    return &scene->world[view].sample;
}

void ship_scene_world_replace(unsigned view, const ShipWorldSample *sample,
                              void (*record)(const void *, const ShipWorldSample *), const void *context)
{
    SceneBuffer *scene = &waiting[(waiting_first + waiting_count - 1) % SCENE_WAITING];
    WorldSpan *span = &scene->world[view];
    /* The fixed-rate race has closed its picture and hasn't opened another.
     * Borrow the empty recorder as scratch, never the game's packet arena. */
    if (open_scene.used || camera_set) abort();
    /* A retail section/direction change can reveal new scenery between
     * PAL pictures. Resolve it against the queued picture's dictionary. */
    open_scene.resident = scene->resident;
    if (open_scene.resident) ++open_scene.resident->refs;
    const ShipSceneCamera saved = camera;
    memcpy(camera.position, sample->eye, sizeof camera.position);
    camera_set = true;
    record(context, sample);
    camera_set = false;
    camera = saved;
    const size_t length = open_scene.used, old = span->end - span->first;
    const size_t tail = scene->used - span->end;
    if (length > old) scene_append(scene, length - old);
    if (!failed) {
        if (length != old) {
            memmove(scene->bytes + span->first + length, scene->bytes + span->end, tail);
            for (unsigned i = view + 1; i < scene->views && i < SCENE_RACE_PLAYERS; ++i) {
                scene->world[i].first = scene->world[i].first - old + length;
                scene->world[i].end = scene->world[i].end - old + length;
            }
        }
        if (length) memcpy(scene->bytes + span->first, open_scene.bytes, length);
        span->sample = *sample;
        span->end = span->first + length;
        scene->used = span->end + tail;
        scene->world_changed = true;
    }
    scene_clear(&open_scene);
}

void ship_scene_drawn(uint32_t serial)
{
    for (unsigned i = 0; i < waiting_count; i++) {
        SceneBuffer *scene = &waiting[(waiting_first + i) % SCENE_WAITING];
        if (scene->serial == serial) scene->skipped_draw = false;
    }
}

bool ship_scene_take(uint32_t shown, uint32_t ready, SceneField *field, const uint8_t **records,
                     size_t *bytes, bool *skipped_draw, char *detail, size_t detail_size)
{
    *records = NULL;
    *bytes = 0;
    *skipped_draw = false;
    if (failed) {
        snprintf(detail, detail_size, "%s", failure);
        return false;
    }
    retire_scenes(shown);
    SceneBuffer *scene = NULL;
    if (shown && waiting_count && waiting[waiting_first].serial == shown) {
        scene = &waiting[waiting_first];
        *skipped_draw = scene->skipped_draw;
    }
    /* Keep the classic scene until it flips out, but don't show an older pose
     * in R if reduced timing is turned off before that flip. */
    if (sent_serial > ready) ready = sent_serial;
    if (scene && ready > shown) {
        for (unsigned i = 1; i < waiting_count; i++) {
            SceneBuffer *queued = &waiting[(waiting_first + i) % SCENE_WAITING];
            if (queued->serial != ready) continue;
            scene = queued;
            break;
        }
    }
    const uint64_t start = ship_scene_time();
    publication.used = 0;
    /* The Wii's host reads the section in place, so the field also stands before its records. */
    if (!scene_append(&publication, sizeof *field)) return false;
    *field = (SceneField){
        .head = { .type = SCENE_FIELD, .bytes = sizeof *field },
        .dropped = dropped, .projection_checks = projection_checks,
    };
    projection_checks = 0;
    /* Video and blank fields never sample the atlas. Accumulate their
     * changes until the next scene instead of sending movie VRAM writes. */
    const bool publish_dirty = scene || reset_pending;
    if (reset_pending) {
        field->head.flags |= SCENE_FIELD_RESET;
        publish_texture(0, 0, SCENE_VRAM_W, SCENE_VRAM_H);
        reset_pending = false;
    } else if (publish_dirty && textures_dirty) {
        for (unsigned y = 0, end; y < SCENE_VRAM_H; y = end) {
            end = y + 1;
            if (!dirty[y].hi) continue;
            while (end < SCENE_VRAM_H && dirty[end].lo == dirty[y].lo && dirty[end].hi == dirty[y].hi) end++;
            publish_texture(dirty[y].lo, y, dirty[y].hi - dirty[y].lo, end - y);
        }
    }
    if (publish_dirty && textures_dirty) {
        memset(dirty, 0, sizeof dirty);
        textures_dirty = false;
    }
    if (scene) {
        if (scene->ui) field->head.flags |= SCENE_FIELD_UI;
        if (scene->resident) field->head.flags |= scene->full_world ? SCENE_FIELD_FULL : SCENE_FIELD_RETAIL;
        if (scene->classic_replay) field->head.flags |= SCENE_FIELD_CLASSIC;
        field->serial = scene->serial;
        field->generation = scene->generation;
        field->views = scene->views;
        memcpy(field->display, scene->display, sizeof field->display);
        if (scene->serial != sent_serial || scene->world_changed) {
            if (scene->serial == sent_serial) field->head.flags |= SCENE_FIELD_WORLD;
            scene->world_changed = false;
            if (sent_generation != scene->generation) {
                sent_classic_sky = false;
                memset(sent_meshes, 0, sizeof sent_meshes);
                memset(sent_banks, 0, sizeof sent_banks);
                memset(sent_objects, 0, sizeof sent_objects);
                sent_draws.used = 0;
                published_models.used = 0;
                memset(model_buckets, 0, sizeof model_buckets);
                model_count = 0;
                sent_generation = scene->generation;
            }
            uint32_t model = 0;
            size_t draw_at = 0, repeat_end = 0;
            for (size_t at = 0; !failed && at < scene->used;) {
                const SceneHeader *head = (const void *)(scene->bytes + at);
                at += head->bytes;
                const TrackUse *use = head->type == TRACK_USE ? (const void *)head : NULL;
                const TrackTemplate *base = NULL;
                SceneDraw expanded;
                if (use) {
                    base = &scene->resident->track[use->key.slot];
                    const unsigned id = base->mesh.id;
                    SceneMesh *known = &sent_meshes[id].mesh;
                    if (known->revision != use->revision) {
                        const void *xyz = use->head.bytes == sizeof *use ?
                            (const void *)base->mesh.xyz : (const void *)(use + 1);
                        if (!known->generation || memcmp(known->xyz, xyz, sizeof known->xyz)) {
                            *known = base->mesh;
                            known->revision = use->revision;
                            memcpy(known->xyz, xyz, sizeof known->xyz);
                            void *out = scene_append(&publication, sizeof *known);
                            if (!out) break;
                            memcpy(out, known, sizeof *known);
                        } else known->revision = use->revision;
                    }
                    sent_meshes[id].last_scene = scene->serial;
                }
                if (head->type == SCENE_SCENERY_REF) {
                    const unsigned index = head->flags;
                    if (!sent_objects[index]) {
                        const StaticWorld *w = scene->resident;
                        const SceneModel *snapshot = (const void *)(w->models.bytes + w->offsets[index] - 1);
                        model = publish_model(snapshot);
                        head = (const void *)((const uint8_t *)snapshot + snapshot->head.bytes);
                        sent_objects[index] = true;
                    }
                }
                if (head->type == SCENE_MODEL || head->type == SCENE_CLASSIC_MODEL) {
                    model = publish_model((const void *)head);
                    continue;
                }
                if (head->type == SCENE_MESH) {
                    const SceneMesh *mesh = (const void *)head;
                    SceneMesh *known = &sent_meshes[mesh->id].mesh;
                    uint32_t *last_scene = &sent_meshes[mesh->id].last_scene;
                    if (known->generation) {
                        if (memcmp(known->xyz, mesh->xyz, sizeof mesh->xyz) == 0) {
                            known->revision = mesh->revision;
                            *last_scene = scene->serial;
                            continue;
                        }
                        if (known->revision >= mesh->revision || *last_scene == scene->serial) {
                            failed = true;
                            snprintf(failure, sizeof failure, "mesh %u changed without a new revision", mesh->id);
                            continue;
                        }
                    }
                    *last_scene = scene->serial;
                    *known = *mesh;
                }
                if (head->type == SCENE_SKY && ship_scene_classic && !sent_classic_sky) {
                    void *bank = scene_append(&publication,sizeof(SceneClassicSkyBank));
                    if (!bank) break;
                    memcpy(bank,scene->sky_bank,sizeof(SceneClassicSkyBank));
                    sent_classic_sky=true;
                }
                if (head->type == SCENE_TRACK_BANK) {
                    const SceneTrackBank *bank = (const void *)head;
                    if (sent_banks[bank->bank]) continue;
                    sent_banks[bank->bank] = true;
                }
                /* Reuse draw slots in place, not by mesh id: split views
                 * and sky draws can shift the following view's offsets. */
                if (scene->resident && (use || head->type == SCENE_TRACK)) {
                    const size_t end = draw_at + sizeof(TrackKey);
                    const bool known = end <= sent_draws.used;
                    if (!known && !scene_append(&sent_draws, end - sent_draws.used)) break;
                    TrackKey *prior = (void *)(sent_draws.bytes + draw_at);
                    const bool same = known && use && !memcmp(prior, &use->key, sizeof *prior);
                    draw_at = end;
                    if (same) {
                        SceneHeader *run = repeat_end && repeat_end == publication.used ?
                            (void *)(publication.bytes + repeat_end - sizeof *run) : NULL;
                        if (run && run->flags < UINT16_MAX) ++run->flags;
                        else {
                            run = scene_append(&publication, sizeof *run);
                            if (!run) break;
                            *run = (SceneHeader){SCENE_TRACK_REPEAT, 1, sizeof *run};
                            repeat_end = publication.used;
                        }
                        continue;
                    }
                    if (use) {
                        *prior = use->key;
                        expanded = track_draw(base, prior);
                        head = &expanded.head;
                    } else {
                        /* Sky slots must never alias track slots on a view change. */
                        *prior = (TrackKey){.slot = UINT32_MAX};
                    }
                }
                void *out = scene_append(&publication, head->bytes);
                if (out) {
                    memcpy(out, head, head->bytes);
                    if (head->type == SCENE_INSTANCE || (head->type == SCENE_CLASSIC_INSTANCE &&
                        !((const SceneClassicInstance *)head)->inline_vertices))
                        ((SceneInstance *)out)->mesh = model;
                }
            }
            sent_draws.used = draw_at;
            sent_serial = scene->serial;
        }
    }
    ship_scene_timed(start);
    if (failed) {
        snprintf(detail, detail_size, "%s", failure);
        return false;
    }
    *records = publication.bytes + sizeof *field;
    *bytes = publication.used - sizeof *field;
    field->record_ns = record_ns > UINT32_MAX ? UINT32_MAX : (uint32_t)record_ns;
    record_ns = 0;
    memcpy(publication.bytes, field, sizeof *field);
    return true;
}
