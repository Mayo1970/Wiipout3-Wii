#include "scene_view.h"

#include <string.h>

#include "../classic/classic_present.h"
#include "../scene/scene.h"
#include "gpu_gx.h"

static DecodedScene scene;
static ClassicPresent *classic;

/* scene_read writes the textures into the scene's VRAM itself, so the GX caches are told around it. */
static void texture_writes(const uint8_t *section, size_t bytes, void (*note)(int, int, int, int))
{
    for (size_t at = sizeof(SceneField); at + sizeof(SceneTexture) <= bytes;) {
        SceneTexture t;
        memcpy(&t, section + at, sizeof t);
        if (t.head.type != SCENE_TEXTURE || !t.head.bytes) return;
        note(t.x, t.y, t.w, t.h);
        at += t.head.bytes;
    }
}

const char *scene_view_read(const uint8_t *section, size_t bytes, uint64_t sample_ns)
{
    static char error[160];
    if (scene.vram) {
        gpu_gx_select(GPU_GX_SCENE);
        texture_writes(section, bytes, gpu_gx_before_write);
    }
    const bool ok = scene_read(&scene, section, bytes, sample_ns, error, sizeof error);
    if (scene.vram) {
        gpu_gx_vram(GPU_GX_SCENE, scene.vram);
        gpu_gx_select(GPU_GX_SCENE);
        texture_writes(section, bytes, gpu_gx_written);
        gpu_gx_select(GPU_GX_GAME);
    }
    return ok ? NULL : error;
}

bool scene_view_ready(void)
{
    return scene.field.serial && (scene.field.head.flags & SCENE_FIELD_CLASSIC);
}

uint32_t scene_view_serial(void)
{
    return scene.held;
}

bool scene_view_draw(uint64_t display_ns, int width, int height, int *x, int *y)
{
    double blend = 1;
    if (display_ns && scene.span_ns) {
        const uint64_t elapsed = display_ns > scene.sample_ns ? display_ns - scene.sample_ns : 0;
        if (elapsed < scene.span_ns) blend = (double)elapsed / (double)scene.span_ns;
    }
    *x = scene.field.display[0];
    *y = scene.field.display[1];
    gpu_gx_page(GPU_GX_SCENE, *x, *y, width, height);
    return classic_present_picture(&classic, &scene, blend, !display_ns, COLOUR_DITHER, NULL, width, height);
}
