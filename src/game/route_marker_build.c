/* Game-code notice: src/game/UPSTREAM_NOTICE. */
#include "game_scalars.h"
#include "route_markers.h"
#include "gte_math.h"
#include "heap.h"
#include "transform_ops.h"
#include <libgte.h>
#include <libgpu.h>
#include "ship_abort.h"
#include "asset.h"
#include <string.h>

void ship_circuit_markers_build(const ShipSectionMarkers *state,ShipSectionMarker *out,
    int32_t *count,uint16_t *counter,const int16_t routes[3][3],int32_t *main_count,int32_t *route_count)
{
    Section *section=state->circuit->sections;
    int32_t route=0;
    int keep=1;
    *state->glow_count=0;*main_count=0;
    do {
        section->route=route;
        *count=ship_section_markers_build(state,section,out,*count,counter,routes);
        if(section->branch&&(section->branch->flags&8)){
            Section *fork=section;
            section=section->branch;++route;
            do {
                section->route=route;
                *count=ship_section_markers_build(state,section,out,*count,counter,routes);
                section=section->next;++route;
            }while(!section->branch);
            section=fork->next;
            section->route=route;
            *count=ship_section_markers_build(state,section,out,*count,counter,routes);
            ++*main_count;
            if(section==state->circuit->sections)keep=0;
        }
        ++route;section=section->next;++*main_count;
        if(section==state->circuit->sections)keep=0;
    }while(keep);
    *route_count=route;
}

/* 80124bc4. Integer products and sums retain the game's wrapping arithmetic. */
void ship_route_marker_initialize(Gte *gte, RouteMarker *entry, const Circuit *circuit,
                                  TrackFace *face, Section *section)
{
    const TrackPoint *points = circuit->points;
    int32_t center[3] = {0};
    for (unsigned f = 0; f < 2; ++f) {
        int32_t sum[3] = {0};
        for (unsigned v = 0; v < 4; ++v) {
            const TrackPoint *p = &points[face[f].point[v]];
            sum[0] += p->vx; sum[1] += p->vy; sum[2] += p->vz;
        }
        for (unsigned a = 0; a < 3; ++a) center[a] += sum[a] >> 2;
    }
    for (unsigned a = 0; a < 3; ++a) center[a] >>= 1;
    entry->transform.t[0] = center[0]; entry->transform.t[1] = center[1] - 250;
    entry->transform.t[2] = center[2];
    const TrackPoint *p = &points[face->point[2]], *q = &points[face->point[1]],
                     *r = &points[face->point[3]];
    int32_t x = p->vx-q->vx, y = p->vy-q->vy, z = p->vz-q->vz;
    int32_t length = (int16_t)ship_square_root0(gte, x*x+y*y+z*z);
    if (!length) abort();
    entry->width = (int16_t)(length*2+600);
    entry->transform.m[0][0] = (int32_t)((uint32_t)x<<12)/length;
    entry->transform.m[1][0] = (int32_t)((uint32_t)y<<12)/length;
    entry->transform.m[2][0] = (int32_t)((uint32_t)z<<12)/length;
    const int32_t edge[3] = {(q->vx-p->vx)>>5, (q->vy-p->vy)>>5, (q->vz-p->vz)>>5};
    int32_t side[3] = {(r->vx-p->vx)>>5, (r->vy-p->vy)>>5, (r->vz-p->vz)>>5};
    for (unsigned col = 1; col < 3; ++col) {
        int32_t normal[3] = {edge[1]*side[2]-edge[2]*side[1],
            edge[2]*side[0]-edge[0]*side[2], edge[0]*side[1]-edge[1]*side[0]};
        length = (int32_t)ship_square_root0(gte, normal[0]*normal[0]+normal[1]*normal[1]+normal[2]*normal[2]);
        if (!length) abort();
        for (unsigned a = 0; a < 3; ++a) normal[a] = (int32_t)((uint32_t)normal[a]<<12)/length;
        length = (int32_t)ship_square_root0(gte, normal[0]*normal[0]+normal[1]*normal[1]+normal[2]*normal[2]);
        if (!length) abort();
        for (unsigned a = 0; a < 3; ++a) {
            entry->transform.m[a][col] = (int32_t)((uint32_t)normal[a]<<12)/length;
            side[a] = normal[a]>>5;
        }
    }
    entry->state = 0; entry->face = face; entry->section = section;
    entry->edge_midpoint = (TrackPoint){(p->vx+r->vx)>>1, ((p->vy+r->vy)>>1)-250, (p->vz+r->vz)>>1};
    p = &points[face[1].point[0]]; q = &points[face[1].point[1]];
    entry->next_midpoint = (TrackPoint){(p->vx+q->vx)>>1, ((p->vy+q->vy)>>1)-250, (p->vz+q->vz)>>1};
}

/* 8012583c. Odd packed vertices store z before x/y. */
void ship_route_marker_vertices(const RouteMarker *marker, VariableRecordList *mesh,
                                int16_t angle, int16_t scale)
{
    int16_t *vertices = (int16_t *)mesh->table;
    const int16_t step = marker->width/6;
    for (unsigned i = 0; i < 3; ++i) {
        const int16_t a = (int16_t)(angle+(i<<12)/3);
        const int32_t sine = rsin(a), cosine = rcos(a);
        for (unsigned inner = 0; inner < 2; ++inner) {
            const int16_t radius = inner ? scale>>1 : scale;
            const int16_t y = (radius*sine)>>12, z = (radius*cosine)>>12;
            for (unsigned row = 0; row < 7; ++row) {
                unsigned n = i+row*3+inner*21, k = n*3+n%2;
                vertices[k] = (int16_t)((int32_t)step*((int32_t)row-3));
                vertices[k+1] = y; vertices[n&1 ? k-1 : k+2] = z;
            }
        }
    }
}

/* 80125ef0. Only the original initialized bytes are written. */
void ship_route_marker_model(const RouteMarker *marker, ObjectHeader *node, heap_blk *heap,
                             TransformObject *parent, const ShipRouteMarkerMaterial *material)
{
    strcpy(node->list.name, material->name);
    node->list.vertex_count = 41; node->list.count = 36; node->list.xz_radius = 0xccc;
    node->list.table = ship_heap_alloc_rear(heap,252);
    if (!node->list.table) abort();
    ship_route_marker_vertices(marker,&node->list,0,60);
    uint8_t *records = ship_heap_alloc_rear(heap,1080);
    if (!records) abort();
    node->list.records = (VariableRecord *)records;
    const QuadTextureResource *t = material->texture;
    for (unsigned pair = 0; pair < 18; ++pair) {
        unsigned group = pair/3*3, v = pair, level = pair/3;
        uint8_t *quad = records+pair*60, *color = quad+36;
        quad[0] = 8; quad[1] = 5;
        ship_asset_put16(quad+2,material->texture_base);
        ship_asset_put16(quad+4,(uint16_t)t->header.component_2_or_clut);
        const uint16_t page = GetTPage(t->header.component_0_or_depth,1,t->pixel_x,t->pixel_y);
        ship_asset_put16(quad+6,page);
        quad[8] = t->u_top_left[0]; quad[9] = t->v_top_left[0];
        quad[10] = (uint16_t)(t->u_top_right[0]|t->u_top_right[1]<<8)>>1;
        quad[11] = t->v_top_right[0]; quad[12] = t->u_bottom_left[0]; quad[13] = t->v_bottom_left[0];
        quad[14] = (uint16_t)(t->u_bottom_right[0]|t->u_bottom_right[1]<<8)>>1; quad[15] = t->v_bottom_right[0];
        quad[16] = v; quad[17] = v+3; quad[18] = v==group+2 ? group : v+1;
        quad[19] = v==group+2 ? group+3 : v+4;
        color[0] = 7; color[1] = 5; color[4] = v+21; color[5] = v+24;
        color[6] = quad[18]+21; color[7] = quad[19]+21;
        for (unsigned corner = 0; corner < 4; ++corner) {
            int16_t brightness = material->levels[level+(corner&1)];
            quad[20+corner*4] = brightness*4; quad[21+corner*4] = brightness*24;
            quad[22+corner*4] = brightness*48;
            memcpy(color+8+corner*4,material->palette[level+(corner&1)],3);
        }
    }
    TransformObject *transform = ship_heap_alloc_rear(heap,sizeof *transform);
    if (!transform) abort();
    node->transform = transform; transform->parent = parent;
    transform->unknown_48 = 0; transform->unknown_4c = 0; node->next = NULL;
    ship_matrix_copy(&marker->transform,(MATRIX *)transform);
    ship_matrix_copy(&marker->transform,(MATRIX *)transform->cached_transform);
}

/* 8012640c. Frame wrap and untouched record alpha/padding are intentional. */
void ship_route_marker_animate(RouteMarker *marker, VariableRecordList *mesh,
                               const ShipRouteMarkerMaterial *material)
{
    const QuadTextureResource *t = material->texture;
    const int16_t u0 = (int16_t)ship_asset_u16(t->u_top_left), v0 = (int16_t)ship_asset_u16(t->v_top_left);
    const int16_t u1 = (int16_t)ship_asset_u16(t->u_top_right), v2 = (int16_t)ship_asset_u16(t->v_bottom_left);
    const int32_t half_width = (u1-u0)>>1, half_height = (v2-v0)>>1;
    const int32_t next_frame = (uint16_t)marker->state+1;
    marker->state = (int16_t)next_frame;
    const int16_t u_shift = half_width&next_frame, v_shift = half_height&next_frame;
    uint8_t *record = (uint8_t *)mesh->records;
    for (int32_t i = 0; i < mesh->count; ++i) {
        if (record[0] == 8) {
            int32_t left = i>=9 ? t->u_top_left[0]+u_shift : t->u_top_left[0]+half_width-u_shift;
            int32_t right = i>=9 ? t->u_top_left[0]+u_shift+half_width : t->u_top_right[0]-u_shift;
            record[8] = left; record[9] = t->v_top_left[0]+v_shift;
            record[10] = right; record[11] = record[9];
            record[12] = left; record[13] = t->v_top_left[0]+v_shift+half_height;
            record[14] = right; record[15] = record[13];
        } else if (record[0] == 7) {
            for (unsigned corner = 0; corner < 4; ++corner) {
                uint8_t *rgb = record+8+corner*4;
                if (next_frame&1) memset(rgb,0,3);
                else memcpy(rgb,material->palette[(int16_t)(i>>1)/3+(corner&1)],3);
            }
        }
        record += ship_record_size(record[0]);
    }
    const uint8_t outer[2][3] = {{16,96,192},{10,90,186}};
    const uint8_t inner[2][3] = {{16,96,192},{8,56,108}};
    memcpy(marker->face[-1].tint_bytes,outer[next_frame&1],3);
    memcpy(marker->face[2].tint_bytes,outer[next_frame&1],3);
    memcpy(marker->face[0].tint_bytes+4,inner[next_frame&1],3);
    memcpy(marker->face[1].tint_bytes+4,inner[next_frame&1],3);
}

/* 800f29e8. The first face's pad tint is independent of its bonus flag. */
int32_t ship_section_markers_build(const ShipSectionMarkers *state, Section *section,
    ShipSectionMarker *out, int32_t count, uint16_t *counter, const int16_t routes[3][3])
{
    TrackFace *face = state->circuit->faces+section->face;
    while (!(face->flags&1)) ++face;
    for (unsigned side = 0; side < 2; ++side) {
        TrackFace *current = face+side;
        if (state->strip_glow) {
            current->flags &= (uint8_t)~0x40;
            memcpy(current->tint_bytes+4,current->tint_bytes,3);
        }
        if (current->flags&10) {
            if ((state->game_mode!=1 && state->game_mode!=8 && state->bonus_options->weapons_enabled) ||
                (state->game_mode==8 && state->challenge_kind!=2)) {
                const uint8_t rgb[3] = {255,35,117};
                memcpy(current->tint_bytes,rgb,3); memcpy(current->tint_bytes+4,rgb,3);
                current->texture_index = 3;
            }
            out[count].section = section; out[count].value = 0; out[count].timer = 0;
            out[count].kind = (current->flags&8 ? 6 : 2)-(int32_t)side*2;
            ++count;
        }
        if ((current->flags&0x20) && (!side || !(current->flags&10))) {
            const uint8_t rgb[3] = {state->white_pads?255:35,state->white_pads?255:35,255};
            memcpy(current->tint_bytes,rgb,3); memcpy(current->tint_bytes+4,rgb,3);
        }
        if (current->flags&0x40) {
            const uint8_t rgb[3] = {16,96,192};
            memcpy(current->tint_bytes,rgb,3); memcpy(current->tint_bytes+4,rgb,3);
            state->glow_faces[(*state->glow_count)++] = current;
        }
        if (!side) for (unsigned i = 0; i < 3; ++i) {
            if (routes[i][0]!=section->route) continue;
            face[0].flags |= 0x80; face[1].flags |= 0x80;
            if ((state->setup->checkpoints_enabled || state->game_mode==8) && state->game_mode!=7) {
                const uint8_t rgb[3] = {16,96,192};
                memcpy(face[-1].tint_bytes,rgb,3); memcpy(face[0].tint_bytes+4,rgb,3);
                memcpy(face[2].tint_bytes,rgb,3); memcpy(face[1].tint_bytes+4,rgb,3);
                face[-1].texture_index = 1; face[2].texture_index = 1;
            }
            ++*counter;
            ship_route_marker_initialize(state->gte,&state->markers[i],state->circuit,face,section);
        }
    }
    return count;
}
