/* Derived from ag3-decomp; game-code notice: src/game/UPSTREAM_NOTICE. */
#include "circuit_resources.h"
#include "asset.h"
#include "scene_record.h"
#include "ship_abort.h"
#include <string.h>

void ship_circuit_fix_triangles(ShipCircuitResources *resources,const ShipSceneModels *scene,s16 texture_base)
{
 static const u8 strides[4]={14,24,20,30};Circuit *c=&resources->circuit;
 if(!resources->triangle_source)return;
 if((size_t)c->section_count>UINT32_MAX/sizeof(*resources->batches))abort();
 resources->batches=ship_heap_alloc_rear(ship_active_heap,c->section_count*sizeof(*resources->batches));if(!resources->batches)abort();
 u32 offset=0;
 for(s32 i=0;i<c->section_count;++i){
 if(offset>resources->triangle_bytes||resources->triangle_bytes-offset<2)abort();
 const u8 *group=resources->triangle_source+offset;u32 span=group[0],count=group[1];
 if(span<2||span>resources->triangle_bytes-offset||count>UINT32_MAX/sizeof(ShipCircuitTriangle))abort();
 ShipCircuitBatch *batch=&resources->batches[i];batch->count=count;
 batch->triangles=ship_heap_alloc_rear(ship_active_heap,count*sizeof(*batch->triangles));if(!batch->triangles)abort();
 u32 at=2;
 for(u32 j=0;j<count;++j){if(at>span||span-at<14)abort();const u8 *wire=group+at;u8 flags=wire[10];unsigned kind=flags>>6;
 if(strides[kind]>span-at)abort();
 ShipCircuitTriangle *out=&batch->triangles[j];memset(out,0,sizeof *out);
 out->owner_offset=ship_asset_u32(wire+6);
 if(out->owner_offset!=UINT32_MAX){for(size_t k=0;k<scene->owner_count;++k)if(scene->owners[k].wire_offset==out->owner_offset){out->owner_frame=(const u32 *)scene->owners[k].object;break;}if(!out->owner_frame)abort();}
 ShipRenderTriangle *t=&out->triangle;t->flags=flags;t->visible=true;t->texture=UINT32_MAX;
 for(unsigned k=0;k<3;++k){u16 index=ship_asset_u16(wire+k*2);if(index>=c->point_count)abort();t->point[k]=(const ShipTrackPoint *)&c->points[index];t->color[k]=(CVECTOR){wire[11],wire[12],wire[13],0};}
 if(kind&2)for(unsigned k=1;k<3;++k)t->color[k]=(CVECTOR){wire[11+k*3],wire[12+k*3],wire[13+k*3],0};
 if(kind&1){unsigned field=kind==1?14:20;s16 index=(s16)(ship_asset_u16(wire+field)+texture_base);
 const ShipTextureStore *textures=scene->textures;if(index<0||index>=textures->count||!textures->textures[index])abort();const QuadTextureResource *tex=textures->textures[index];
 u16 page=(flags&4)?GetTPage(tex->header.component_0_or_depth,1,tex->pixel_x,tex->pixel_y):tex->header.component_1_or_tpage;
 t->texture=((u32)tex->header.component_2_or_clut<<16)|page;s16 du=(s16)ship_asset_u16(tex->u_top_left),dv=(s16)ship_asset_u16(tex->v_top_left);
 for(unsigned k=0;k<3;++k)t->uv[k]=(u8)(wire[field+4+k*2]+du)|((u16)(u8)(wire[field+5+k*2]+dv)<<8);}
 if(scene->textures->mirror){const ShipTrackPoint *point=t->point[0];t->point[0]=t->point[1];t->point[1]=point;
 if(kind&2){CVECTOR rgb=t->color[0];t->color[0]=t->color[1];t->color[1]=rgb;}
 if(kind&1){u16 uv=t->uv[0];t->uv[0]=t->uv[1];t->uv[1]=uv;}}
 at+=strides[kind];}
 offset+=span;}
}
void ship_circuit_draw_batch(const ShipCircuitBatch *batch, ShipRenderer *renderer, u32 frame,
                             unsigned selector)
{
    for (unsigned i = 0; i < batch->count; ++i) {
        const ShipCircuitTriangle *entry = &batch->triangles[i];
        if (entry->owner_frame && *entry->owner_frame != frame) continue;
        const ShipRenderTriangle *t = &entry->triangle;
        const bool check = ship_scene_check_projection();
        const uint8_t *packet = check ? renderer->packets : NULL;
        ship_renderer_triangle(renderer, t, selector);
        if (!check || !t->visible) continue;

        {
            int32_t xyz[3][3];
            for (unsigned k = 0; k < 3; k++) {
                xyz[k][0] = t->point[k]->x;
                xyz[k][1] = t->point[k]->y;
                xyz[k][2] = t->point[k]->z;
            }
            const ShipTriangleWorkspace *work = renderer->triangle_workspace;
            const unsigned kind = t->flags >> 6;
            const unsigned level = work->subdivision[(selector << 2) | ((t->flags >> 4) & 3)];
            if (packet != renderer->packets && (gte_read_data(renderer->gte, 7) >> 5) >= 26 && !level) {
                static const size_t xy[4][3] = {
                    { offsetof(POLY_F3, x0), offsetof(POLY_F3, x1), offsetof(POLY_F3, x2) },
                    { offsetof(POLY_FT3, x0), offsetof(POLY_FT3, x1), offsetof(POLY_FT3, x2) },
                    { offsetof(POLY_G3, x0), offsetof(POLY_G3, x1), offsetof(POLY_G3, x2) },
                    { offsetof(POLY_GT3, x0), offsetof(POLY_GT3, x1), offsetof(POLY_GT3, x2) },
                };
                for (unsigned k = 0; k < 3; k++) {
                    const uint32_t actual = psyz_prim_get32(packet + xy[kind][k]);
                    ship_scene_world_projection(xyz[work->indices[k]], actual, "circuit packet");
                }
            } else {
                for (unsigned k = 0; k < 3; k++)
                    ship_scene_world_projection(xyz[k], work->vertex[k].sxy, "circuit batch");
            }
        }
    }
}

SceneDraw ship_circuit_triangle_material(const ShipRenderTriangle *t)
{
    SceneDraw draw = { .corners = 3, .tpage = (uint16_t)t->texture, .clut = (uint16_t)(t->texture >> 16),
        .flags = (t->flags & 64 ? SCENE_DRAW_TEXTURED : 0) | (t->flags & 4 ? SCENE_DRAW_SEMI : 0)
               | (t->flags & 1 ? SCENE_DRAW_CULL : 0) };
    for (unsigned k = 0; k < 3; ++k) {
        draw.uv[k] = t->uv[k];
        memcpy(draw.color[k], &t->color[t->flags & 128 ? k : 0], 3);
    }
    return draw;
}
