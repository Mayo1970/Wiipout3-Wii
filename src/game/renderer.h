/* Game renderer reconstructed from 8016f94c..801719dc. Geometry and GP0
 * words retain PS1 widths; only runtime pointers and packet links widen. */
#ifndef SHIP_GAME_PRIMITIVE_RENDERER_H
#define SHIP_GAME_PRIMITIVE_RENDERER_H

#include <libgpu.h>
#include <libgte.h>
#include "gte_native.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef SHIP_ORDERING_TAG_DEFINED
typedef OT_TYPE ShipOrderingTag;
#endif

typedef struct { int32_t x, y, z; } ShipTrackPoint;
typedef struct {
    int16_t point[4], normal[3];
    uint8_t texture, flags, color[4], reserved[4];
} ShipTrackFace;

/* Scratchpad layouts hold PS1 memory: kind-3 particles read them back as words. */
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#pragma scalar_storage_order little-endian
#endif
typedef struct {
    int16_t x, y, z, pad;
    int16_t sx, sy;
    uint16_t depth;
    int16_t outside;
} ShipTrackVertex;

typedef struct {
    uint32_t sxy;
    int16_t x, y, z, pad;
    CVECTOR color;
    uint16_t uv, reserved;
} ShipTriangleVertex;

typedef struct {
    ShipTriangleVertex vertex[6];
    uint8_t subdivision[32], indices[36];
} ShipTriangleWorkspace;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#pragma scalar_storage_order default
#endif

/* packed is u | v << 8 on every host. */
typedef union {
    uint16_t packed;
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
    struct { uint8_t v, u; } bytes;
#else
    struct { uint8_t u, v; } bytes;
#endif
} ShipClipUV;

typedef struct {
    int32_t mode, offset[3], depth_bias;
    int16_t (*vertices)[6];
    uint8_t indices[4];
    CVECTOR colors[4];
    ShipClipUV uv[4];
    int16_t x[4], y[4], z[4];
    uint16_t clut, tpage;
    int16_t count;
    uint8_t attributes, flags;
} ShipClipInput;

typedef struct { int16_t index[4]; } ShipClipOrder;

/* A skipped sky needs only its projection inputs until Classic is requested. */
typedef struct { Gte gte; int cell; bool pending; } ShipSkyProjection;

typedef struct {
    Gte *gte;
    ShipOrderingTag *ot;
    uint8_t *packets;
    POLY_FT4 *quads;
    POLY_FT3 *split;
    ShipClipInput *clip;
    /* Retail's 1 KB at 1f800000: the track, model and triangle passes and the
     * effects reuse it, and kind-3 particles read what they leave. */
    uint32_t *shared;
    ShipTrackVertex *track_workspace;
    ShipTriangleWorkspace *triangle_workspace;
    int32_t translation[3];
    int32_t width, height;
    int32_t screen, horizontal, vertical, near;
    ShipClipOrder quad_order, tri_order;
    ShipSkyProjection *defer_sky;
} ShipRenderer;

typedef struct {
    const ShipTrackPoint *point[3];
    CVECTOR color[3];
    uint16_t uv[3];
    uint32_t texture;
    uint8_t flags;
    bool visible;
} ShipRenderTriangle;

_Static_assert(sizeof(ShipTrackPoint) == 12, "track point wire layout");
_Static_assert(sizeof(ShipTrackFace) == 24, "track face wire layout");
_Static_assert(sizeof(ShipTrackVertex) == 16, "track projection workspace");
_Static_assert(sizeof(ShipTriangleVertex) == 20, "triangle workspace layout");
_Static_assert(sizeof(ShipTriangleWorkspace) == 188, "triangle lookup layout");

static inline void ship_renderer_link(ShipOrderingTag *bucket, void *packet)
{
    /* The tag is the first word of both the native OT entry and the guest
     * 32-bit ordering-table word. */
    OT_TYPE *header = packet;
    header->tag = bucket->tag;
    bucket->tag = (uintptr_t)packet;
}

/* The track buffers are preinitialised FT4/FT3 arrays, as in the game.
 * Workspace needs 2 + 2*face_count + 11 track vertices. Returns whether the
 * projected strip passed the common-outside rejection. */
bool ship_renderer_track(ShipRenderer *ctx, const ShipTrackPoint *points,
                         const ShipTrackFace *faces, unsigned first,
                         unsigned face_count, unsigned selector,
                         const uint8_t *texture_table);
void ship_renderer_triangle(ShipRenderer *ctx, const ShipRenderTriangle *triangle,
                            unsigned selector);
void ship_renderer_clip(ShipRenderer *ctx);

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#pragma scalar_storage_order little-endian
#endif
typedef struct { int16_t sx, sy; uint16_t depth, outside; } ShipModelVertex;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#pragma scalar_storage_order default
#endif
typedef struct { uint32_t rotation[5]; int32_t translation[3]; } ShipModelMatrix;
typedef struct {
    int16_t (*vertices)[6];
    const uint8_t *primitives;
    const ShipModelMatrix *matrix; /* NULL: use the current camera transform. */
    unsigned vertex_count, primitive_count;
} ShipModel;
struct SceneModelFace;
/* PAL 2X-8X scene ramps (to be validated): what the next PAL update shows. */
typedef struct {
    uint32_t color;         /* the override colour; bit 24 set when known */
    const uint8_t *records; /* the records' flat colours */
    const uint8_t *fade;    /* the records naming the next texture frame */
    uint8_t done, total;    /* current one shows `total` updates, `done` gone */
    uint16_t stamp_tpage, stamp_clut; /* if total is set without records, next FT3/FT4 stamp */
} ShipModelLater;
typedef struct {
    int32_t translation[3], depth_bias;
    const ShipModelLater *later;
    uint32_t color; /* RGB in the low 24 bits. */
    bool track_space, override_color;
    bool verify_projection;
    bool reject_depth_wrap; /* extended world: reject instead of wrapping into the near plane */
    void (*observe)(const struct SceneModelFace *face, const uint32_t *classic_xy);
} ShipModelSettings;
typedef struct { uint32_t sxy[4]; uint16_t index, depth; } ShipBillboardProjection;

/* Vertex pairs are packed x0,y0,z0,z1,x1,y1. Workspace holds the vertex
 * count rounded up to a pair; primitive records retain fixed-width little-endian fields in their asset layout. */
int32_t ship_renderer_model(ShipRenderer *ctx, const ShipModel *model,
                            ShipModelVertex *workspace, const ShipModelSettings *settings);
/* Read the asset polygons without the retail projection, clipping or OT. */
void ship_renderer_model_faces(const uint8_t *record, unsigned count, const ShipModelSettings *settings);
/* Camera rotation is nine signed halfwords; output also preserves the
 * camera matrix produced in the original scratch workspace. */
void ship_renderer_billboard_view(ShipRenderer *ctx, const int16_t rotation[9],
                                  int32_t aspect, int32_t screen, int32_t distance,
                                  MATRIX *matrix);
/* Positive count; output needs 49 slots: the provisional 49th projection
 * is written before the original 48-visible-object overflow is reported. */
int32_t ship_renderer_billboards(ShipRenderer *ctx, const void *records,
                                 size_t stride, unsigned count, int32_t angle,
                                 int32_t aspect, ShipBillboardProjection output[49]);

#endif
