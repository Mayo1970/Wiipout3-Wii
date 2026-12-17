/* Derived from ag3-decomp; game-code notice: src/game/UPSTREAM_NOTICE. */
#include "billboards.h"
#include "scene_effect.h"
#include <stddef.h>
#include <string.h>

_Static_assert(offsetof(QuadRecord, owner) == 24, "billboard scalar prefix");

static void billboard_material(POLY_FT4 *poly, const QuadTextureResource *texture, const QuadRecord *record)
{
    setcode(poly, record->flags & 1 ? 0x2e : 0x2c);
    setRGB0(poly, record->unk15, record->unk16, record->unk17);
    setUV4(poly, texture->u_top_left[0], texture->v_top_left[0], texture->u_top_right[0], texture->v_top_right[0],
           texture->u_bottom_left[0], texture->v_bottom_left[0], texture->u_bottom_right[0], texture->v_bottom_right[0]);
    poly->clut = texture->header.component_2_or_clut;
    poly->tpage = record->flags & 1 ? GetTPage(texture->header.component_0_or_depth, 1, texture->pixel_x,
                                             texture->pixel_y) : texture->header.component_1_or_tpage;
}

static SceneEffect scene_billboard(const ShipBillboards *scene, const ViewCamera *camera,
                                   const int32_t translation[3], int32_t index, const POLY_FT4 *material)
{
    const QuadRecord *record = index < scene->count ? &scene->records[index] :
        &scene->extra_lights[index - scene->count];
    SceneEffect draw = { .kind = SCENE_EFFECT_BILLBOARD, .corners = 4, .space = SCENE_EFFECT_HALF,
        .billboard.width = record->unk0c, .billboard.height = record->unk0e,
        .billboard.turn = record->unk12, .billboard.captured_roll = camera->rot[2],
        .billboard.captured_aspect = scene->aspect };
    if (index >= scene->loaded) {
        draw.motion_key = index < scene->count ? scene->transient_keys[index - scene->loaded] :
            scene->light_keys[index - scene->count];
        const uint32_t group = draw.motion_key & 0xf0000000u;
        if (group == SCENE_EFFECT_KEY_WEAPON || group == SCENE_EFFECT_KEY_PLASMA)
            draw.space |= SCENE_EFFECT_VOLUME;
        if (ship_scene_classic_live && group == SCENE_EFFECT_KEY_WEAPON && (draw.motion_key & 63u) < 32)
            memcpy(draw.billboard.origin, scene->burst_origin[(draw.motion_key >> 6) & 31u],
                   sizeof draw.billboard.origin);
    }
    for (unsigned a = 0; a < 3; a++) draw.billboard.anchor[a] = (uint32_t)record->pos[a] + translation[a];
    ship_scene_effect_ft4(&draw, material);
    return draw;
}

/* Only the visibility bit changes on loaded anchors. Inserted bursts
 * continue through the per-frame material path. */
static const SceneEffect *prepare_loaded(const ShipBillboards *scene)
{
    bool initialize;
    SceneEffect *effects = ship_scene_billboard_cache(scene->loaded, &initialize);
    if (!initialize) return effects;
    for (int i = 0; i < scene->loaded; ++i) {
        const QuadRecord *record = &scene->records[i];
        POLY_FT4 material;
        billboard_material(&material, scene->textures[scene->loaded_texture_base + record->unk14], record);
        effects[i] = scene_billboard(scene, &(ViewCamera){0}, (int32_t[3]){0}, i, &material);
    }
    return effects;
}

void ship_billboards_prepare(ShipBillboards *scene)
{
    if (scene->loaded && ship_scene_eager_world()) prepare_loaded(scene);
}

void ship_billboards_submit(ShipRenderer *renderer, ShipBillboards *scene,
                           const ViewCamera *camera)
{
    const int lights = scene->light_count;
    scene->light_count = 0;
    if (scene->count <= 0 && !lights) {
        return;
    }
    /* Only supplemental lights: retail would not even set the view. */
    Gte scratch;
    MATRIX matrix;
    ShipRenderer copy;
    if (!scene->count) {
        scratch = *renderer->gte;
        copy = *renderer;
        copy.gte = &scratch;
        renderer = &copy;
    }
    for (s32 i = 0; i < scene->loaded; ++i) {
        QuadRecord *record = &scene->records[i];
        if (ship_track_object_stamp(record->owner) == (u32)scene->stamp) record->flags |= 0x8000;
        else record->flags &= 0x7fff;
    }
    const TransformObject *root = (const TransformObject *)camera->object->rotation;
    while (root->parent) root = root->parent;
    renderer->translation[0] = camera->object->x;
    renderer->translation[1] = camera->object->y;
    renderer->translation[2] = camera->object->z;
    ship_renderer_billboard_view(renderer, (const s16 *)root, scene->aspect,
                                scene->screen, scene->distance, scene->count ? &scene->matrix : &matrix);
    const bool observe = ship_scene_on;
    SceneEffectCamera view;
    if (observe) {
        const bool original_distance = ship_scene_original_distance();
        const SceneEffect *loaded = scene->loaded && ship_scene_full_world() ? prepare_loaded(scene) : NULL;
        view = ship_scene_effect_camera(renderer->gte);
        for (int32_t i = 0; i < scene->count + lights; i++) {
            const QuadRecord *record = i < scene->count ? &scene->records[i] : &scene->extra_lights[i - scene->count];
            if ((original_distance || i >= scene->loaded) && !(record->flags & 0x8000)) continue;
            if (!ship_scene_classic_live && !ship_scene_in_range(record->pos[0], record->pos[1], record->pos[2])) continue;
            if (loaded && i < scene->loaded) {
                SceneEffect draw = loaded[i];
                draw.billboard.captured_roll = camera->rot[2];
                draw.billboard.captured_aspect = scene->aspect;
                for (unsigned a = 0; a < 3; ++a)
                    draw.billboard.anchor[a] = (uint32_t)draw.billboard.anchor[a] + renderer->translation[a];
                ship_scene_effect(&view, &draw, NULL, "billboard");
                continue;
            }
            const int32_t base = i < scene->loaded ? scene->loaded_texture_base : scene->inserted_texture_base;
            POLY_FT4 material;
            billboard_material(&material, scene->textures[base + record->unk14], record);
            const SceneEffect draw = scene_billboard(scene, camera, renderer->translation, i, &material);
            ship_scene_effect(&view, &draw, NULL, "billboard");
        }
    }
    if (!scene->count) return;
    const uint8_t *first = renderer->packets;
    s32 count = ship_renderer_billboards(renderer, scene->records, sizeof(QuadRecord),
        (unsigned)scene->count, -(s32)camera->rot[2], scene->aspect, scene->projected);
    if (count != -1) {
        for (s32 i = 0; i < count; ++i) {
            POLY_FT4 *poly = (POLY_FT4 *)renderer->packets;
            const ShipBillboardProjection *projected = &scene->projected[i];
            const QuadRecord *record = &scene->records[projected->index];
            setlen(poly, 9);
            setcode(poly, 0x2c);
            psyz_prim_put32(PSYZ_PRIM_AT(poly, x0), projected->sxy[0]);
            psyz_prim_put32(PSYZ_PRIM_AT(poly, x1), projected->sxy[1]);
            psyz_prim_put32(PSYZ_PRIM_AT(poly, x2), projected->sxy[2]);
            psyz_prim_put32(PSYZ_PRIM_AT(poly, x3), projected->sxy[3]);
            if (!(record->flags & 0x8000)) continue;
            s32 base = projected->index < scene->loaded ? scene->loaded_texture_base :
                                                        scene->inserted_texture_base;
            billboard_material(poly, scene->textures[base + record->unk14], record);
            ship_renderer_link(&renderer->ot[projected->depth], poly);
            renderer->packets += sizeof *poly;
            if (observe && ship_scene_check_projection()) {
                const SceneEffect draw = scene_billboard(scene, camera, renderer->translation, projected->index, poly);
                ship_scene_effect_verify(&view, &draw, projected->sxy, "billboard");
            }
        }
    }
    if (ship_scene_classic_live || ship_scene_classic_full) ship_scene_classic_replace(first, renderer->packets);
    if (!scene->hold_effects) ship_billboards_advance(renderer->gte, scene);
}
